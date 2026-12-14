#include "pch.h"
#include "ai/providers/AnthropicProvider.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <stdexcept>
#include <utility>

#include "ai/ImagePayload.h"

namespace answered::ai {

namespace {

constexpr int kDefaultMaxTokens = 4096;

std::string toLowerAscii(std::string value)
{
    for (char& ch : value) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return value;
}

std::string trimAscii(std::string value)
{
    const size_t begin = value.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return {};
    }
    const size_t end = value.find_last_not_of(" \t\r\n");
    return value.substr(begin, end - begin + 1);
}

int readInt(const nlohmann::json& object, const char* key)
{
    if (object.contains(key) && object[key].is_number_integer()) {
        return object[key].get<int>();
    }
    return 0;
}

ErrorInfo streamError(const std::string& providerName, const std::string& errorType)
{
    ErrorInfo error;
    error.detail = errorType.empty() ? "stream error" : "stream error type='" + errorType + "'";

    if (errorType == "authentication_error" || errorType == "permission_error") {
        error.category = ErrorCategory::InvalidApiKey;
        error.userMessage = providerName + " rejected the API key.";
    } else if (errorType == "rate_limit_error") {
        error.category = ErrorCategory::RateLimit;
        error.userMessage = providerName + " is rate limiting requests. Try again shortly.";
        error.retryable = true;
    } else if (errorType == "overloaded_error") {
        error.category = ErrorCategory::Provider;
        error.userMessage = providerName + " is overloaded. Try again later.";
        error.retryable = true;
    } else {
        error.category = ErrorCategory::Provider;
        error.userMessage = providerName + " reported an error while streaming.";
    }
    return error;
}

class AnthropicStreamSession : public StreamSession
{
public:
    using HttpErrorMapper = std::function<ErrorInfo(int, std::string_view)>;

    AnthropicStreamSession(std::string providerId, std::string providerName, std::string model,
                           HttpErrorMapper errorMapper)
        : m_providerId(std::move(providerId))
        , m_providerName(std::move(providerName))
        , m_model(std::move(model))
        , m_errorMapper(std::move(errorMapper))
    {
    }

    void onResponseHead(int status, const std::string& contentType,
                        std::vector<StreamEvent>& events) override
    {
        if (m_failed || status < 200 || status >= 300) {
            return;
        }
        const std::string lower = toLowerAscii(contentType);
        if (!lower.empty() && lower.find("text/event-stream") == std::string::npos) {
            fail(ErrorInfo{ ErrorCategory::InvalidResponse,
                m_providerName + " returned an unexpected content type.",
                "content-type='" + lower.substr(0, 96) + "'" }, events);
        }
    }

    void onData(std::string_view bytes, std::vector<StreamEvent>& events) override
    {
        if (m_failed || m_completed) {
            return;
        }
        m_framer.feed(bytes, m_frames);
        dispatchFrames(events);
    }

    void onComplete(std::vector<StreamEvent>& events) override
    {
        if (m_failed || m_completed) {
            return;
        }
        m_framer.flush(m_frames);
        dispatchFrames(events);
        if (m_failed || m_completed) {
            return;
        }
        if (!m_stopped) {
            fail(ErrorInfo{ ErrorCategory::InvalidResponse,
                m_providerName + " ended the stream unexpectedly.",
                "no message_stop event" }, events);
            return;
        }
        finish(events);
    }

    void onHttpError(int status, std::string_view body,
                     std::vector<StreamEvent>& events) override
    {
        ErrorInfo error = m_errorMapper
            ? m_errorMapper(status, body)
            : ErrorInfo{ ErrorCategory::Provider,
                m_providerName + " returned an error.",
                "HTTP " + std::to_string(status), status };
        fail(std::move(error), events);
    }

    void onTransportError(ErrorCategory category, const std::string& detail,
                          std::vector<StreamEvent>& events) override
    {
        ErrorInfo error;
        error.category = category;
        error.detail = detail;
        switch (category) {
        case ErrorCategory::Timeout:
            error.userMessage = "The " + m_providerName + " request timed out.";
            error.retryable = true;
            break;
        case ErrorCategory::Network:
            error.userMessage =
                m_providerName + " could not be reached. Check the network connection.";
            error.retryable = true;
            break;
        default:
            error.userMessage = "The request to " + m_providerName + " failed.";
            break;
        }
        fail(std::move(error), events);
    }

private:
    void dispatchFrames(std::vector<StreamEvent>& events)
    {
        size_t index = 0;
        while (index < m_frames.size() && !m_failed && !m_completed) {
            const std::string frame = std::move(m_frames[index]);
            ++index;
            handleFrame(frame, events);
        }
        m_frames.erase(m_frames.begin(),
            m_frames.begin() + static_cast<std::ptrdiff_t>(index));
    }

    void handleFrame(const std::string& raw, std::vector<StreamEvent>& events)
    {
        const std::string trimmed = trimAscii(raw);
        if (trimmed.empty()) {
            return;
        }

        nlohmann::json json;
        try {
            json = nlohmann::json::parse(trimmed);
        } catch (...) {
            fail(ErrorInfo{ ErrorCategory::InvalidResponse,
                m_providerName + " sent a malformed streaming response.",
                "invalid JSON frame" }, events);
            return;
        }

        if (!json.is_object() || !json.contains("type") || !json["type"].is_string()) {
            fail(ErrorInfo{ ErrorCategory::InvalidResponse,
                m_providerName + " sent a streaming event without a type.",
                "missing event type" }, events);
            return;
        }

        const std::string type = json["type"].get<std::string>();

        if (type == "ping") {
            return;
        }
        if (type == "message_start") {
            if (json.contains("message") && json["message"].is_object()) {
                const nlohmann::json& message = json["message"];
                if (message.contains("model") && message["model"].is_string()) {
                    m_model = message["model"].get<std::string>();
                }
                if (message.contains("usage") && message["usage"].is_object()) {
                    readInputUsage(message["usage"]);
                }
            }
            return;
        }
        if (type == "content_block_start") {
            if (json.contains("content_block") && json["content_block"].is_object()) {
                const nlohmann::json& block = json["content_block"];
                if (block.contains("type") && block["type"].is_string() &&
                    block["type"].get<std::string>() == "text" &&
                    block.contains("text") && block["text"].is_string()) {
                    emitText(block["text"].get<std::string>(), events);
                }
            }
            return;
        }
        if (type == "content_block_delta") {
            if (json.contains("delta") && json["delta"].is_object()) {
                const nlohmann::json& delta = json["delta"];
                if (delta.contains("type") && delta["type"].is_string() &&
                    delta["type"].get<std::string>() == "text_delta" &&
                    delta.contains("text") && delta["text"].is_string()) {
                    emitText(delta["text"].get<std::string>(), events);
                }
            }
            return;
        }
        if (type == "content_block_stop") {
            return;
        }
        if (type == "message_delta") {
            if (json.contains("usage") && json["usage"].is_object()) {
                readOutputUsage(json["usage"]);
            }
            return;
        }
        if (type == "message_stop") {
            m_stopped = true;
            finish(events);
            return;
        }
        if (type == "error") {
            std::string errorType;
            if (json.contains("error") && json["error"].is_object() &&
                json["error"].contains("type") && json["error"]["type"].is_string()) {
                errorType = json["error"]["type"].get<std::string>();
                if (errorType.size() > 64) {
                    errorType.resize(64);
                }
            }
            fail(streamError(m_providerName, errorType), events);
            return;
        }
        // Unknown future event types are ignored (the API is additive).
    }

    void readInputUsage(const nlohmann::json& usage)
    {
        int prompt = readInt(usage, "input_tokens");
        // Cached input is billed/consumed separately by the API.
        prompt += readInt(usage, "cache_creation_input_tokens");
        prompt += readInt(usage, "cache_read_input_tokens");
        if (prompt > 0) {
            m_usage.promptTokens = prompt;
        }
    }

    void readOutputUsage(const nlohmann::json& usage)
    {
        const int output = readInt(usage, "output_tokens");
        if (output > 0) {
            m_usage.completionTokens = output;
        }
        if (m_usage.promptTokens.has_value() && m_usage.completionTokens.has_value()) {
            m_usage.totalTokens = *m_usage.promptTokens + *m_usage.completionTokens;
        }
    }

    void emitText(const std::string& text, std::vector<StreamEvent>& events)
    {
        if (text.empty()) {
            return;
        }
        m_text += text;
        events.push_back(StreamTextDelta{ 0, text });
    }

    void finish(std::vector<StreamEvent>& events)
    {
        if (m_failed || m_completed) {
            return;
        }
        m_completed = true;
        Response response;
        response.text = m_text;
        response.status = CompletionStatus::Completed;
        response.usage = m_usage;
        response.providerId = m_providerId;
        response.model = m_model;
        events.push_back(StreamCompleted{ 0, std::move(response) });
    }

    void fail(ErrorInfo error, std::vector<StreamEvent>& events)
    {
        if (m_failed || m_completed) {
            return;
        }
        m_failed = true;
        events.push_back(StreamError{ 0, std::move(error) });
    }

    std::string m_providerId;
    std::string m_providerName;
    std::string m_model;
    HttpErrorMapper m_errorMapper;
    SseFramer m_framer;
    std::vector<std::string> m_frames;
    std::string m_text;
    Usage m_usage;
    bool m_stopped{false};
    bool m_completed{false};
    bool m_failed{false};
};

} // namespace

AnthropicProvider::AnthropicProvider()
    : AnthropicProvider(Config{})
{
}

AnthropicProvider::AnthropicProvider(Config config)
    : m_config(std::move(config))
{
}

ProviderCapabilities AnthropicProvider::capabilities() const
{
    ProviderCapabilities capabilities;
    capabilities.streaming = true;
    capabilities.requiresApiKey = true;
    capabilities.supportsSystemInstruction = true;
    // API version 2026-10-21 rejects temperature/top_p/top_k.
    capabilities.supportsTemperature = false;
    capabilities.supportsMaxTokens = true;
    capabilities.supportsImage = true;
    return capabilities;
}

bool AnthropicProvider::supportsImageForModel(const std::string& model) const
{
    std::string lower = model;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    // Claude 3 and later accept image blocks; Claude 2/Instant are text-only.
    return lower.rfind("claude-", 0) == 0 &&
           lower.rfind("claude-2", 0) != 0 &&
           lower.rfind("claude-instant", 0) != 0;
}

HttpRequest AnthropicProvider::buildRequest(const Request& request,
                                            const std::string& apiKey) const
{
    if (apiKey.empty()) {
        throw std::invalid_argument("No API key is configured.");
    }
    if (request.model.empty()) {
        throw std::invalid_argument("No model is selected.");
    }
    if (request.messages.empty()) {
        throw std::invalid_argument("The request contains no messages.");
    }

    nlohmann::json messages = nlohmann::json::array();
    std::string system = request.systemInstructions;
    for (const ChatMessage& message : request.messages) {
        if (message.role == Role::System) {
            if (!system.empty()) {
                system += "\n\n";
            }
            system += message.content;
            continue;
        }
        const char* role = message.role == Role::Assistant ? "assistant" : "user";
        messages.push_back({ { "role", role }, { "content", message.content } });
    }

    if (messages.empty()) {
        throw std::invalid_argument("The request contains no user or assistant messages.");
    }

    // Image blocks belong to the current prompt (the last user message from
    // the conversation), captured before the context message is appended.
    size_t promptIndex = messages.size();
    for (size_t i = messages.size(); i > 0; --i) {
        if (messages[i - 1].value("role", std::string()) == "user") {
            promptIndex = i - 1;
            break;
        }
    }
    if (!request.images.empty()) {
        if (!supportsImageForModel(request.model)) {
            throw std::invalid_argument(
                "The selected Anthropic model does not support image input.");
        }
        if (request.images.size() > kMaxImagesPerRequest) {
            throw std::invalid_argument("Too many images in one request.");
        }
        if (promptIndex == messages.size()) {
            throw std::invalid_argument("An image requires a user message.");
        }
        nlohmann::json blocks = nlohmann::json::array();
        for (const ImageAttachment& image : request.images) {
            std::string imageError;
            if (!validateImagePayload(image.mimeType, image.bytes.size(), &imageError)) {
                throw std::invalid_argument(imageError);
            }
            // Documented Anthropic image media types.
            if (image.mimeType != "image/png" && image.mimeType != "image/jpeg" &&
                image.mimeType != "image/webp") {
                throw std::invalid_argument(
                    "Anthropic accepts PNG, JPEG or WebP images.");
            }
            blocks.push_back({ { "type", "image" },
                { "source", { { "type", "base64" },
                              { "media_type", image.mimeType },
                              { "data", base64Encode(image.bytes) } } } });
        }
        const std::string text = messages[promptIndex]["content"].get<std::string>();
        if (!text.empty()) {
            blocks.push_back({ { "type", "text" }, { "text", text } });
        }
        messages[promptIndex]["content"] = std::move(blocks);
    }

    // Include userContext (personalization + attachments + summary) when
    // enabled. This respects the five per-request context controls and ensures
    // the serialized payload matches the ContextBuildResult that will be sent
    // to the AI engine. The userContext content is: personalization (if toggle
    // on), attachments DOC_START/DOC_END delimited (if toggle on), and summary
    // SUMMARY_START/SUMMARY_END delimited (if toggle on). System instructions
    // and the current user prompt are excluded because they are already placed
    // in the system message and latest user message respectively.
    if (!request.userContext.empty()) {
        // Append userContext as a user message to avoid duplicating content
        // that is already in the system field or the current prompt message.
        messages.push_back({ { "role", "user" }, { "content", request.userContext } });
    }

    nlohmann::json body;
    body["model"] = request.model;
    // max_tokens is required by the Messages API.
    body["max_tokens"] = request.maxTokens.value_or(kDefaultMaxTokens);
    // Assigned after every message mutation so no message is dropped.
    body["messages"] = std::move(messages);
    body["stream"] = true;
    if (!system.empty()) {
        body["system"] = system;
    }

    // Provider-specific extras (for example thinking). Core and removed
    // parameters stay protected so the request remains valid for the pinned
    // API version.
    if (request.providerOptions.is_object()) {
        for (auto it = request.providerOptions.begin(); it != request.providerOptions.end(); ++it) {
            const std::string& key = it.key();
            if (key == "model" || key == "messages" || key == "stream" ||
                key == "max_tokens" || key == "system" ||
                key == "temperature" || key == "top_p" || key == "top_k") {
                continue;
            }
            body[key] = it.value();
        }
    }

    HttpRequest http;
    http.url = m_config.endpoint;
    http.method = L"POST";
    http.contentType = L"application/json";
    http.proxyMode = HttpProxyMode::System;
    http.headers.push_back(HttpHeader{ L"x-api-key", std::wstring(apiKey.begin(), apiKey.end()) });
    http.headers.push_back(HttpHeader{ L"anthropic-version", L"2026-10-21" });
    http.body = body.dump();
    return http;
}

std::unique_ptr<StreamSession> AnthropicProvider::createSession(const Request& request) const
{
    return std::make_unique<AnthropicStreamSession>(m_config.providerId, displayName(),
        request.model,
        [this](int status, std::string_view body) { return translateHttpError(status, body); });
}

ErrorInfo AnthropicProvider::translateHttpError(int status, std::string_view) const
{
    ErrorInfo error;
    error.httpStatus = status;
    error.detail = "HTTP " + std::to_string(status);

    switch (status) {
    case 400:
    case 404:
    case 413:
    case 422:
        error.category = ErrorCategory::Provider;
        error.userMessage = "Anthropic could not use this request. Check the model and settings.";
        break;
    case 401:
    case 403:
        error.category = ErrorCategory::InvalidApiKey;
        error.userMessage = "Anthropic rejected the API key.";
        break;
    case 429:
        error.category = ErrorCategory::RateLimit;
        error.userMessage = "Anthropic is rate limiting requests. Try again shortly.";
        error.retryable = true;
        break;
    case 529:
        error.category = ErrorCategory::Provider;
        error.userMessage = "Anthropic is overloaded. Try again later.";
        error.retryable = true;
        break;
    default:
        error.category = ErrorCategory::Provider;
        error.retryable = status >= 500;
        error.userMessage = status >= 500
            ? "The Anthropic service reported an error. Try again later."
            : "Anthropic returned an error.";
        break;
    }
    return error;
}

std::vector<std::string> AnthropicProvider::knownModels() const
{
    // Official Claude API ids current on 2026-12-10. Availability depends on
    // the account; the model selector also accepts custom ids.
    return {
        "claude-sonnet-5-5",
        "claude-opus-5-5",
        "claude-haiku-5-5",
        "claude-fable-5-2",
        "claude-sonnet-4-6",
        "claude-haiku-4-5"
    };
}

} // namespace answered::ai
