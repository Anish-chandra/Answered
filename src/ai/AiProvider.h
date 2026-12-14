#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "ai/AiHttp.h"
#include "ai/AiTypes.h"

namespace answered::ai {

// ---------------------------------------------------------------------------
// Provider capabilities
// ---------------------------------------------------------------------------

struct ProviderCapabilities {
    bool streaming{false};
    bool requiresApiKey{true};
    bool supportsSystemInstruction{false};
    bool supportsTemperature{false};
    bool supportsMaxTokens{false};
    bool supportsImage{false};
};

// Connection test result structure
struct ConnectionTestResult {
    bool success = false;
    std::string error;
    std::string provider;
    std::string model;
};

// Performs one real HTTP request against the provider's models/tags endpoint
// using the supplied key (empty for key-less local providers such as Ollama).
// Must only run after an explicit user action; the key is never logged or
// included in the result.
ConnectionTestResult testProviderConnection(const std::string& providerId,
                                            const std::string& modelId,
                                            const std::string& apiKey);

// ---------------------------------------------------------------------------
// Event sink
// ---------------------------------------------------------------------------
//
// Receives events produced by a provider on the engine worker thread. The
// engine implementation stamps the request ID and enqueues the event; it
// never touches ImGui or UI objects.
class EventSink
{
public:
    virtual ~EventSink() = default;
    virtual void emit(uint64_t requestId, StreamEvent event) = 0;
    virtual bool isCancelled() const = 0;
};

// ---------------------------------------------------------------------------
// Streaming parser contract
// ---------------------------------------------------------------------------
//
// One session per request. Raw transport chunks are fed in as they arrive;
// the session performs framing (SSE / NDJSON), translation and accumulation.
// Events produced here carry requestId 0; the engine stamps them.
//
// Implementations must tolerate arbitrary chunk boundaries: one network read
// is not one event.
class StreamSession
{
public:
    virtual ~StreamSession() = default;

    // Called once with the response head before any body bytes. Providers can
    // validate the status/content type here. Default: no-op.
    virtual void onResponseHead(int status, const std::string& contentType,
                                std::vector<StreamEvent>& events)
    {
        (void)status;
        (void)contentType;
        (void)events;
    }

    // Consume raw response bytes.
    virtual void onData(std::string_view bytes, std::vector<StreamEvent>& events) = 0;

    // The body ended normally: emit StreamCompleted with the final response.
    virtual void onComplete(std::vector<StreamEvent>& events) = 0;

    // HTTP status >= 400: translate into a StreamError.
    virtual void onHttpError(int status, std::string_view body,
                             std::vector<StreamEvent>& events) = 0;

    // Transport failure (network/timeout): translate into a StreamError.
    virtual void onTransportError(ErrorCategory category, const std::string& detail,
                                  std::vector<StreamEvent>& events) = 0;
};

// ---------------------------------------------------------------------------
// Provider interface
// ---------------------------------------------------------------------------
//
// A provider translates the provider-independent Request into an HTTP request
// and parses the streamed response. Providers never touch the UI, the engine
// queues or global state.
class Provider
{
public:
    virtual ~Provider() = default;

    virtual const char* id() const = 0;
    virtual const char* displayName() const = 0;
    virtual ProviderCapabilities capabilities() const { return {}; }
    virtual bool requiresApiKey() const { return capabilities().requiresApiKey; }

    // Accurate per-model vision capability. The base implementation reports
    // no vision support: a provider only overrides this for models whose
    // documented API accepts image input. A supportsImage flag alone is never
    // treated as proof that a model can see.
    virtual bool supportsImageForModel(const std::string& model) const
    {
        (void)model;
        return false;
    }

    // Request translation (pure function).
    virtual HttpRequest buildRequest(const Request& request, const std::string& apiKey) const = 0;

    // Creates the per-request stream parser/translator.
    virtual std::unique_ptr<StreamSession> createSession(const Request& request) const = 0;

    // Model identifiers this provider is known to serve. The UI lists them
    // but never claims they are available for the current account: the API
    // reports unsupported models as structured errors.
    virtual std::vector<std::string> knownModels() const { return {}; }

    // Structured provider error translation.
    virtual ErrorInfo translateHttpError(int status, std::string_view body) const
    {
        // The body is deliberately not copied into the error detail: provider
        // error bodies are response content and must not reach logs.
        (void)body;
        ErrorInfo error;
        error.httpStatus = status;
        error.detail = "HTTP " + std::to_string(status);
        switch (status) {
        case 401:
        case 403:
            error.category = ErrorCategory::InvalidApiKey;
            error.userMessage = "The API key was rejected by the provider.";
            break;
        case 408:
        case 504:
            error.category = ErrorCategory::Timeout;
            error.userMessage = "The provider did not answer in time.";
            error.retryable = true;
            break;
        case 429:
            error.category = ErrorCategory::RateLimit;
            error.userMessage = "The provider is rate limiting requests. Try again later.";
            error.retryable = true;
            break;
        default:
            error.category = ErrorCategory::Provider;
            error.userMessage = "The provider returned an error.";
            error.retryable = status >= 500;
            break;
        }
        return error;
    }

    virtual ErrorInfo translateTransportError(ErrorCategory category, const std::string& detail) const
    {
        ErrorInfo error;
        error.category = category;
        error.detail = detail;
        switch (category) {
        case ErrorCategory::Timeout:
            error.userMessage = "The request timed out.";
            error.retryable = true;
            break;
        case ErrorCategory::Network:
            error.userMessage = "The provider could not be reached. Check the network connection.";
            error.retryable = true;
            break;
        default:
            error.userMessage = "The request failed.";
            break;
        }
        return error;
    }

    // Test-only hook used by tests/AiEngineTests.cpp to produce events without
    // a network. Production providers leave this returning false.
    virtual bool executeLocally(const Request& request, EventSink& sink,
                                const CancellationToken& token) const
    {
        (void)request;
        (void)sink;
        (void)token;
        return false;
    }
};

// ---------------------------------------------------------------------------
// SSE framing helper (shared by HTTP streaming providers)
// ---------------------------------------------------------------------------
//
// Splits raw bytes into complete server-sent-event frames. Multi-line `data:`
// fields are joined with '\n'. Comment lines are ignored. A frame is emitted
// when a blank line terminates it.
class SseFramer
{
public:
    void feed(std::string_view bytes, std::vector<std::string>& frames)
    {
        for (char ch : bytes) {
            if (ch == '\n') {
                processLine(frames);
            } else if (ch != '\r') {
                m_line.push_back(ch);
            }
        }
    }

    void flush(std::vector<std::string>& frames)
    {
        if (!m_line.empty()) {
            processLine(frames);
        }
        if (!m_data.empty()) {
            frames.push_back(std::move(m_data));
            m_data.clear();
        }
    }

private:
    void processLine(std::vector<std::string>& frames)
    {
        if (m_line.empty()) {
            if (!m_data.empty()) {
                frames.push_back(std::move(m_data));
                m_data.clear();
            }
            return;
        }
        if (m_line.compare(0, 5, "data:") == 0) {
            std::string_view value(m_line);
            value.remove_prefix(5);
            if (!value.empty() && value.front() == ' ') {
                value.remove_prefix(1);
            }
            if (!m_data.empty()) {
                m_data.push_back('\n');
            }
            m_data.append(value);
        }
        m_line.clear();
    }

    std::string m_line;
    std::string m_data;
};

} // namespace answered::ai
