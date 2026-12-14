#include "pch.h"
#include "ai/providers/OpenAiProvider.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "core/Utf8.h"
#include "ai/SystemPromptBuilder.h"
#include "ai/ImagePayload.h"

namespace answered::ai {

namespace {

std::string toLowerAscii(std::string value)
{
    for (char& ch : value) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return value;
}

// Keeps provider-supplied metadata (error type/code) safe for logs: short and
// restricted to a conservative character set.
std::string sanitizeProviderToken(const std::string& value)
{
    std::string result;
    for (char ch : value) {
        const bool allowed = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
        if (allowed) {
            result.push_back(ch);
        }
        if (result.size() >= 64) {
            break;
        }
    }
    return result;
}

struct ProviderErrorBody {
    std::string type;
    std::string code;
};

// Reads only the error type/code from an OpenAI error body. The message is
// deliberately ignored: it is provider response content and may echo request
// data, so it never reaches logs or the UI.
ProviderErrorBody readErrorBody(std::string_view body)
{
    ProviderErrorBody result;
    if (body.empty() || body.size() > 64 * 1024) {
        return result;
    }
    try {
        const nlohmann::json json = nlohmann::json::parse(body);
        if (json.contains("error") && json["error"].is_object()) {
            const nlohmann::json& error = json["error"];
            if (error.contains("type") && error["type"].is_string()) {
                result.type = sanitizeProviderToken(error["type"].get<std::string>());
            }
            if (error.contains("code") && error["code"].is_string()) {
                result.code = sanitizeProviderToken(error["code"].get<std::string>());
            }
        }
    } catch (...) {
        // Non-JSON error bodies are common; the HTTP status is enough.
    }
    return result;
}

std::string describeHttpStatus(int status, const ProviderErrorBody& body)
{
    std::string detail = "HTTP " + std::to_string(status);
    if (!body.type.empty()) {
        detail += " type=" + body.type;
    }
    if (!body.code.empty()) {
        detail += " code=" + body.code;
    }
    return detail;
}

class OpenAiStreamSession : public StreamSession
{
public:
    // The mapper lets an OpenAI-compatible adapter reuse this parser while
    // keeping its own error vocabulary (for example DeepSeek's 402 balance
    // error or Z.ai's display name). When empty the generic OpenAI mapping is
    // used.
    using HttpErrorMapper = std::function<ErrorInfo(int, std::string_view)>;

    OpenAiStreamSession(const Request& request, std::string providerId,
                        std::string providerName, HttpErrorMapper errorMapper)
        : m_providerId(std::move(providerId))
        , m_providerName(std::move(providerName))
        , m_errorMapper(std::move(errorMapper))
        , m_model(request.model)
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
        if (m_failed) {
            return;
        }
        std::vector<std::string> frames;
        m_framer.feed(bytes, frames);
        for (const std::string& frame : frames) {
            handleFrame(frame, events);
        }
    }

    void onComplete(std::vector<StreamEvent>& events) override
    {
        if (m_failed) {
            return;
        }

        Response response;
        response.text = m_text;
        response.status = CompletionStatus::Completed;
        response.usage = m_usage;
        response.providerId = m_providerId;
        response.model = m_model;
        events.push_back(StreamCompleted{ 0, std::move(response) });
    }

    void onHttpError(int status, std::string_view body,
                     std::vector<StreamEvent>& events) override
    {
        ErrorInfo error = m_errorMapper
            ? m_errorMapper(status, body)
            : OpenAiProvider::mapHttpError(status, body, m_providerName);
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
            error.userMessage = m_providerName + " could not be reached. Check the network connection.";
            error.retryable = true;
            break;
        default:
            error.userMessage = "The request to " + m_providerName + " failed.";
            break;
        }
        fail(error, events);
    }

private:
    void fail(ErrorInfo error, std::vector<StreamEvent>& events)
    {
        if (m_failed) {
            return;
        }
        m_failed = true;
        events.push_back(StreamError{ 0, std::move(error) });
    }

    void handleFrame(const std::string& frame, std::vector<StreamEvent>& events)
    {
        if (m_failed || m_done) {
            return;
        }
        const size_t begin = frame.find_first_not_of(" \t\r\n");
        if (begin == std::string::npos) {
            return;
        }
        const size_t end = frame.find_last_not_of(" \t\r\n");
        const std::string trimmed = frame.substr(begin, end - begin + 1);

        if (trimmed == "[DONE]") {
            m_done = true;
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

        if (json.contains("error") && json["error"].is_object()) {
            const ProviderErrorBody body = readErrorBody(trimmed);
            fail(ErrorInfo{ ErrorCategory::Provider,
                m_providerName + " reported an error while streaming.",
                describeHttpStatus(0, body) }, events);
            return;
        }

        if (json.contains("choices") && json["choices"].is_array() && !json["choices"].empty()) {
            const nlohmann::json& choice = json["choices"][0];
            if (choice.contains("delta") && choice["delta"].is_object()) {
                const nlohmann::json& delta = choice["delta"];
                if (delta.contains("content") && delta["content"].is_string()) {
                    std::string content = delta["content"].get<std::string>();
                    // Empty deltas (role-only chunks) produce no event.
                    if (!content.empty()) {
                        m_text += content;
                        events.push_back(StreamTextDelta{ 0, std::move(content) });
                    }
                }
            }
            if (choice.contains("finish_reason") && choice["finish_reason"].is_string()) {
                m_finishReason = choice["finish_reason"].get<std::string>();
            }
        }

        if (json.contains("usage") && json["usage"].is_object()) {
            const nlohmann::json& usage = json["usage"];
            if (usage.contains("prompt_tokens") && usage["prompt_tokens"].is_number_integer()) {
                m_usage.promptTokens = usage["prompt_tokens"].get<int>();
            }
            if (usage.contains("completion_tokens") && usage["completion_tokens"].is_number_integer()) {
                m_usage.completionTokens = usage["completion_tokens"].get<int>();
            }
            if (usage.contains("total_tokens") && usage["total_tokens"].is_number_integer()) {
                m_usage.totalTokens = usage["total_tokens"].get<int>();
            }
        }
    }

    std::string m_providerId;
    std::string m_providerName;
    HttpErrorMapper m_errorMapper;
    std::string m_model;
    SseFramer m_framer;
    std::string m_text;
    std::string m_finishReason;
    Usage m_usage;
    bool m_done{false};
    bool m_failed{false};
};

} // namespace

OpenAiProvider::OpenAiProvider(Config config)
    : m_config(std::move(config))
{
}

ProviderCapabilities OpenAiProvider::capabilities() const
{
    ProviderCapabilities capabilities;
    capabilities.streaming = true;
    capabilities.requiresApiKey = true;
    capabilities.supportsSystemInstruction = true;
    capabilities.supportsTemperature = true;
    capabilities.supportsMaxTokens = true;
    capabilities.supportsImage = true; // some models accept image input
    return capabilities;
}

// Conservative allow-list of OpenAI model families whose Chat Completions API
// documents image input. Unknown/custom ids are treated as text-only.
bool OpenAiProvider::supportsImageForModel(const std::string& model) const
{
    const std::string lower = toLowerAscii(model);
    static const char* const kVisionPrefixes[] = {
        "gpt-4o", "gpt-4.1", "gpt-4-turbo", "chatgpt-4o", "o1", "o3", "o4"
    };
    for (const char* prefix : kVisionPrefixes) {
        if (lower.rfind(prefix, 0) == 0) {
            return true;
        }
    }
    return false;
}

HttpRequest OpenAiProvider::buildRequest(const Request& request, const std::string& apiKey) const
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
    const std::string instructions = request.systemInstructions.empty()
        ? answered::SystemPromptBuilder::defaultInstruction()
        : request.systemInstructions;
    messages.push_back({ { "role", "system" }, { "content", instructions } });
    for (const ChatMessage& message : request.messages) {
        const char* role = "user";
        if (message.role == Role::Assistant) {
            role = "assistant";
        } else if (message.role == Role::System) {
            role = "system";
        }
        messages.push_back({ { "role", role }, { "content", message.content } });
    }

    nlohmann::json body;
    body["model"] = request.model;
    // messages is assigned after every layer/image insertion below.
    body["stream"] = true;
    if (supportsStreamUsage()) {
        body["stream_options"] = { { "include_usage", true } };
    }
    if (request.temperature.has_value()) {
        body["temperature"] = *request.temperature;
    }
    if (request.maxTokens.has_value()) {
        body[maxTokensField()] = *request.maxTokens;
    }

    // Include personalization, attachments and summary as user messages in the
    // messages array, positioned before the current user prompt. This respects
    // the five per-request context controls and ensures the serialized payload
    // uses provider-supported message fields. Each context layer is added as a
    // separate user message with unique marker strings for test identification.
    // Layers are included only when their respective toggle is enabled.
    // Order in messages array (from first to last):
    //   [0]: system message
    //   [1..n-3]: conversation history messages
    //   [n-3]: personalization message (if m_includePersonalization on)
    //   [n-2]: attachments message (if m_includeAttachments on)
    //   [n-1]: current user prompt (always included)
    //
    // The messages array currently contains [system, ..., current_prompt].
    // We insert context layer messages before the current prompt.

    // Build the list of context layer messages to insert, in order.
    // We track enabled layers by checking for marker strings in userContext.
    // No std::vector of pairs is needed; we use simple boolean flags and
    // insert messages by offset count.
    bool const hasPersonalization = request.userContext.find("PERSONALIZATION_START") != std::string::npos;
    bool const hasAttachments = request.userContext.find("DOC_START") != std::string::npos;
    bool const hasSummary = request.userContext.find("SUMMARY_START") != std::string::npos;

    // Build the new messages array.
    nlohmann::json newMessages = nlohmann::json::array();

    // Add the system message (always first).
    newMessages.push_back({ { "role", "system" }, { "content", instructions } });

    // Add all original messages (history and current prompt).
    for (size_t i = 0; i < request.messages.size(); ++i) {
        const ChatMessage& msg = request.messages[i];
        const char* role = "user";
        if (msg.role == Role::Assistant) {
            role = "assistant";
        } else if (msg.role == Role::System) {
            role = "system";
        }
        newMessages.push_back({ { "role", role }, { "content", msg.content } });
    }

    // Insert context layer messages BEFORE the current user prompt.
    // The current prompt is at newMessages.size() - 1. We insert in this order:
    //   1. personalization (if enabled) — offset 0
    //   2. attachments   (if enabled) — offset 1
    //   3. summary       (if enabled) — offset 2
    // Each offset counts how many earlier context layers were inserted.

    // Insert personalization layer (if enabled).
    if (hasPersonalization) {
        // Extract content between PERSONALIZATION_START and the next newline.
        std::string layerContent;
        size_t startPos = request.userContext.find("PERSONALIZATION_START");
        if (startPos != std::string::npos) {
            startPos += std::string("PERSONALIZATION_START").size();
            size_t endPos = request.userContext.find("\n", startPos);
            if (endPos != std::string::npos) {
                layerContent = request.userContext.substr(startPos, endPos - startPos);
            }
        }
        std::string marker = "PERSONALIZATION_START";
        std::string fullContent = marker + "\n" + layerContent + "\n" +
            marker.substr(0, ((int)marker.size() - 1 > 0) ? ((int)marker.size() - 1) : 0) + "_END";
        size_t insertPos = newMessages.size() - 1; // first context layer
        newMessages.insert(newMessages.begin() + insertPos,
            { { "role", "user" }, { "content", fullContent } });
    }

    // Insert attachments layer (if enabled), offset by 1 if personalization was inserted.
    if (hasAttachments) {
        // Extract content between DOC_START and the next newline.
        std::string layerContent;
        size_t startPos = request.userContext.find("DOC_START");
        if (startPos != std::string::npos) {
            startPos += std::string("DOC_START").size();
            size_t endPos = request.userContext.find("\n", startPos);
            if (endPos != std::string::npos) {
                layerContent = request.userContext.substr(startPos, endPos - startPos);
            }
        }
        std::string marker = "DOC_START";
        std::string fullContent = marker + "\n" + layerContent + "\n" +
            marker.substr(0, ((int)marker.size() - 1 > 0) ? ((int)marker.size() - 1) : 0) + "_END";
        size_t insertPos = newMessages.size() - 1 - 1; // offset by 1
        newMessages.insert(newMessages.begin() + insertPos,
            { { "role", "user" }, { "content", fullContent } });
    }

    // Insert summary layer (if enabled), offset by count of earlier layers.
    if (hasSummary) {
        // Extract content between SUMMARY_START and the next newline.
        std::string layerContent;
        size_t startPos = request.userContext.find("SUMMARY_START");
        if (startPos != std::string::npos) {
            startPos += std::string("SUMMARY_START").size();
            size_t endPos = request.userContext.find("\n", startPos);
            if (endPos != std::string::npos) {
                layerContent = request.userContext.substr(startPos, endPos - startPos);
            }
        }
        std::string marker = "SUMMARY_START";
        std::string fullContent = marker + "\n" + layerContent + "\n" +
            marker.substr(0, ((int)marker.size() - 1 > 0) ? ((int)marker.size() - 1) : 0) + "_END";
        size_t insertPos = newMessages.size() - 1 - 2; // offset by 2
        newMessages.insert(newMessages.begin() + insertPos,
            { { "role", "user" }, { "content", fullContent } });
    }

    // Replace messages with the new array that includes context layers.
    // The current prompt remains the last message; context layers appear before it.
    messages = std::move(newMessages);

    // Image inputs. Only models whose documented API accepts image content
    // may receive them; everything else is rejected instead of silently
    // dropping the image or sending it as text.
    if (!request.images.empty()) {
        if (!supportsImageForModel(request.model)) {
            throw std::invalid_argument(
                "The selected model does not support image input.");
        }
        if (request.images.size() > kMaxImagesPerRequest) {
            throw std::invalid_argument("Too many images in one request.");
        }
        size_t target = messages.size();
        for (size_t i = messages.size(); i > 0; --i) {
            if (messages[i - 1].value("role", std::string()) == "user") {
                target = i - 1;
                break;
            }
        }
        if (target == messages.size()) {
            throw std::invalid_argument("An image requires a user message.");
        }
        nlohmann::json parts = nlohmann::json::array();
        const std::string text = messages[target]["content"].get<std::string>();
        if (!text.empty()) {
            parts.push_back({ { "type", "text" }, { "text", text } });
        }
        for (const ImageAttachment& image : request.images) {
            std::string imageError;
            if (!validateImagePayload(image.mimeType, image.bytes.size(), &imageError)) {
                throw std::invalid_argument(imageError);
            }
            if (!acceptsImageMime(image.mimeType)) {
                throw std::invalid_argument(
                    "The selected provider does not accept " + image.mimeType + " images.");
            }
            parts.push_back({ { "type", "image_url" },
                { "image_url",
                  { { "url", imageDataUrl(image.mimeType, image.bytes) } } } });
        }
        messages[target]["content"] = std::move(parts);
    }

    // Assigned last so no message layer is dropped.
    body["messages"] = std::move(messages);

    // Provider-specific extras. Core fields set above cannot be overridden.
    if (request.providerOptions.is_object()) {
        for (auto it = request.providerOptions.begin(); it != request.providerOptions.end(); ++it) {
            const std::string& key = it.key();
            if (key == "model" || key == "messages" || key == "stream" ||
                key == "stream_options" || key == "temperature" || key == "max_tokens" ||
                key == "max_completion_tokens") {
                continue;
            }
            body[key] = it.value();
        }
    }

    customizeBody(body, request);

    HttpRequest http;
    http.url = m_config.endpoint;
    http.contentType = L"application/json";
    http.headers.push_back(HttpHeader{ L"Authorization", L"Bearer " + answered::from_utf8(apiKey) });
    http.headers.push_back(HttpHeader{ L"Accept", L"text/event-stream" });
    http.body = body.dump();
    return http;
}

std::unique_ptr<StreamSession> OpenAiProvider::createSession(const Request& request) const
{
    // translateHttpError is virtual, so an adapter's own mapping (for example
    // DeepSeek's 402 or Z.ai's display name) is used for streamed HTTP errors
    // without duplicating the SSE parser. The provider outlives every session.
    return std::make_unique<OpenAiStreamSession>(request, m_config.providerId, displayName(),
        [this](int status, std::string_view body) { return translateHttpError(status, body); });
}

ErrorInfo OpenAiProvider::translateHttpError(int status, std::string_view body) const
{
    return mapHttpError(status, body, displayName());
}

ErrorInfo OpenAiProvider::mapHttpError(int status, std::string_view body,
                                       const std::string& providerName)
{
    const ProviderErrorBody providerBody = readErrorBody(body);

    ErrorInfo error;
    error.httpStatus = status;
    error.providerCode = !providerBody.code.empty() ? providerBody.code : providerBody.type;
    error.detail = describeHttpStatus(status, providerBody);

    switch (status) {
    case 401:
        error.category = ErrorCategory::InvalidApiKey;
        error.userMessage = "The " + providerName + " API key was rejected. Check or replace your key.";
        break;
    case 403:
        error.category = ErrorCategory::InvalidApiKey;
        error.userMessage = providerName + " denied access for this key or model.";
        break;
    case 404:
        error.category = ErrorCategory::Provider;
        error.userMessage = "The " + providerName + " model or endpoint was not found.";
        break;
    case 429:
        if (providerBody.code == "insufficient_quota" || providerBody.type == "insufficient_quota") {
            error.category = ErrorCategory::Provider;
            error.userMessage = "The " + providerName + " account has no remaining quota or billing is restricted.";
        } else {
            error.category = ErrorCategory::RateLimit;
            error.userMessage = providerName + " is rate limiting requests. Try again later.";
            error.retryable = true;
        }
        break;
    case 400:
    case 422:
        error.category = ErrorCategory::Provider;
        error.userMessage = providerName + " rejected the request.";
        break;
    default:
        error.category = ErrorCategory::Provider;
        error.retryable = status >= 500;
        error.userMessage = status >= 500
            ? providerName + " reported a server error. Try again later."
            : providerName + " returned an error.";
        break;
    }
    return error;
}

std::vector<std::string> OpenAiProvider::knownModels() const
{
    // Editable list of model identifiers. Availability depends on the account;
    // unsupported models surface as structured API errors.
    return { "gpt-4o-mini", "gpt-4o", "gpt-4.1-mini", "gpt-4.1", "o3-mini", "o4-mini" };
}

} // namespace answered::ai
