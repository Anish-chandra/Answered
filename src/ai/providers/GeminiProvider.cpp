#include "pch.h"
#include "ai/providers/GeminiProvider.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <stdexcept>
#include <utility>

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

std::string trimAscii(std::string value)
{
    const size_t begin = value.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return {};
    }
    const size_t end = value.find_last_not_of(" \t\r\n");
    return value.substr(begin, end - begin + 1);
}

std::string encodePathSegment(const std::string& value)
{
    static const char hex[] = "0123456789ABCDEF";
    std::string encoded;
    encoded.reserve(value.size());
    for (unsigned char ch : value) {
        if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            encoded.push_back(static_cast<char>(ch));
        } else {
            encoded.push_back('%');
            encoded.push_back(hex[ch >> 4]);
            encoded.push_back(hex[ch & 0x0F]);
        }
    }
    return encoded;
}

std::wstring widenAscii(const std::string& value)
{
    return std::wstring(value.begin(), value.end());
}

int readInt(const nlohmann::json& object, const char* key)
{
    if (object.contains(key) && object[key].is_number_integer()) {
        return object[key].get<int>();
    }
    return 0;
}

// Extracts only a short enum-like status token from an error body. The
// human-readable provider message is intentionally never copied.
std::string readErrorStatus(std::string_view body)
{
    if (body.empty()) {
        return {};
    }
    try {
        const nlohmann::json json = nlohmann::json::parse(body);
        if (json.contains("error") && json["error"].is_object() &&
            json["error"].contains("status") && json["error"]["status"].is_string()) {
            std::string status = json["error"]["status"].get<std::string>();
            if (status.size() > 64) {
                status.resize(64);
            }
            return status;
        }
    } catch (...) {
    }
    return {};
}

bool isBlockedFinishReason(const std::string& reason)
{
    return reason == "SAFETY" || reason == "RECITATION" || reason == "BLOCKLIST" ||
        reason == "PROHIBITED_CONTENT" || reason == "SPII" ||
        reason == "IMAGE_SAFETY" || reason == "IMAGE_PROHIBITED_CONTENT" ||
        reason == "PERSON_GENERATION" || reason == "ESCALATION";
}

class GeminiStreamSession : public StreamSession
{
public:
    using HttpErrorMapper = std::function<ErrorInfo(int, std::string_view)>;

    GeminiStreamSession(std::string providerId, std::string providerName, std::string model,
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
        if (!m_sawResponse) {
            fail(ErrorInfo{ ErrorCategory::InvalidResponse,
                m_providerName + " returned an empty stream.",
                "no GenerateContentResponse" }, events);
            return;
        }
        if (m_text.empty() && isBlockedFinishReason(m_finishReason)) {
            fail(ErrorInfo{ ErrorCategory::Provider,
                m_providerName + " stopped the response (" + m_finishReason + ").",
                "finishReason=" + m_finishReason }, events);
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
        if (trimmed.empty() || trimmed == "[DONE]") {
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

        if (!json.is_object()) {
            fail(ErrorInfo{ ErrorCategory::InvalidResponse,
                m_providerName + " sent an unexpected streaming payload.",
                "non-object frame" }, events);
            return;
        }

        if (json.contains("error") && json["error"].is_object()) {
            fail(streamError(json["error"]), events);
            return;
        }

        m_sawResponse = true;

        if (json.contains("modelVersion") && json["modelVersion"].is_string()) {
            m_model = json["modelVersion"].get<std::string>();
        }

        if (json.contains("promptFeedback") && json["promptFeedback"].is_object()) {
            const nlohmann::json& feedback = json["promptFeedback"];
            if (feedback.contains("blockReason") && feedback["blockReason"].is_string()) {
                const std::string reason = feedback["blockReason"].get<std::string>();
                fail(ErrorInfo{ ErrorCategory::Provider,
                    m_providerName + " blocked the prompt (" + reason + ").",
                    "blockReason=" + reason.substr(0, 64) }, events);
                return;
            }
        }

        if (json.contains("candidates") && json["candidates"].is_array()) {
            for (const nlohmann::json& candidate : json["candidates"]) {
                if (!candidate.is_object()) {
                    continue;
                }
                if (candidate.contains("content") && candidate["content"].is_object() &&
                    candidate["content"].contains("parts") &&
                    candidate["content"]["parts"].is_array()) {
                    for (const nlohmann::json& part : candidate["content"]["parts"]) {
                        if (!part.is_object()) {
                            continue;
                        }
                        // Thought parts are reasoning text, not the answer.
                        if (part.contains("thought") && part["thought"].is_boolean() &&
                            part["thought"].get<bool>()) {
                            continue;
                        }
                        if (part.contains("text") && part["text"].is_string()) {
                            emitText(part["text"].get<std::string>(), events);
                        }
                    }
                }
                if (candidate.contains("finishReason") &&
                    candidate["finishReason"].is_string()) {
                    m_finishReason = candidate["finishReason"].get<std::string>();
                }
            }
        }

        if (json.contains("usageMetadata") && json["usageMetadata"].is_object()) {
            readUsage(json["usageMetadata"]);
        }
    }

    ErrorInfo streamError(const nlohmann::json& error) const
    {
        std::string status;
        int code = 0;
        if (error.contains("status") && error["status"].is_string()) {
            status = error["status"].get<std::string>();
        }
        if (error.contains("code") && error["code"].is_number_integer()) {
            code = error["code"].get<int>();
        }

        ErrorInfo result;
        result.detail = status.empty() ? "stream error"
                                       : "stream error status='" + status.substr(0, 64) + "'";

        if (code == 401 || code == 403 || status == "UNAUTHENTICATED" ||
            status == "PERMISSION_DENIED") {
            result.category = ErrorCategory::InvalidApiKey;
            result.userMessage = m_providerName + " rejected the API key.";
        } else if (code == 429 || status == "RESOURCE_EXHAUSTED") {
            result.category = ErrorCategory::RateLimit;
            result.userMessage = m_providerName + " is rate limiting requests. Try again shortly.";
            result.retryable = true;
        } else if (code >= 500 || status == "UNAVAILABLE" || status == "INTERNAL") {
            result.category = ErrorCategory::Provider;
            result.userMessage = m_providerName + " reported a server error. Try again later.";
            result.retryable = true;
        } else {
            result.category = ErrorCategory::Provider;
            result.userMessage = m_providerName + " reported an error while streaming.";
        }
        return result;
    }

    void readUsage(const nlohmann::json& usage)
    {
        const int prompt = readInt(usage, "promptTokenCount");
        const int completion = readInt(usage, "candidatesTokenCount");
        const int thoughts = readInt(usage, "thoughtsTokenCount");
        const int total = readInt(usage, "totalTokenCount");

        if (prompt > 0) {
            m_usage.promptTokens = prompt;
        }
        if (completion > 0) {
            m_usage.completionTokens = completion;
        }
        if (total > 0) {
            m_usage.totalTokens = total;
        } else if (m_usage.promptTokens.has_value() && m_usage.completionTokens.has_value()) {
            m_usage.totalTokens = *m_usage.promptTokens + *m_usage.completionTokens + thoughts;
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
    std::string m_finishReason;
    Usage m_usage;
    bool m_sawResponse{false};
    bool m_completed{false};
    bool m_failed{false};
};

} // namespace

GeminiProvider::GeminiProvider()
    : GeminiProvider(Config{})
{
}

GeminiProvider::GeminiProvider(Config config)
    : m_config(std::move(config))
{
}

ProviderCapabilities GeminiProvider::capabilities() const
{
    ProviderCapabilities capabilities;
    capabilities.streaming = true;
    capabilities.requiresApiKey = true;
    capabilities.supportsSystemInstruction = true;
    capabilities.supportsTemperature = true;
    capabilities.supportsMaxTokens = true;
    capabilities.supportsImage = true;
    return capabilities;
}

bool GeminiProvider::supportsImageForModel(const std::string& model) const
{
    std::string lower = model;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (lower.find("embedding") != std::string::npos) {
        return false;
    }
    // Gemini 1.0 Pro Vision and every later Gemini generation accept images.
    return lower.rfind("gemini-", 0) == 0 || lower.find("vision") != std::string::npos;
}

std::wstring GeminiProvider::streamEndpoint(const std::wstring& endpointBase,
                                            const std::string& model)
{
    std::wstring base = endpointBase;
    while (!base.empty() && base.back() == L'/') {
        base.pop_back();
    }
    return base + L"/" + widenAscii(encodePathSegment(model)) +
        L":streamGenerateContent?alt=sse";
}

HttpRequest GeminiProvider::buildRequest(const Request& request,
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

    nlohmann::json contents = nlohmann::json::array();
    std::string system = request.systemInstructions;

    auto appendMessage = [&contents](const char* role, const std::string& text) {
        // Merge consecutive turns with the same role into one Content with
        // multiple parts; Gemini expects alternating user/model turns.
        if (!contents.empty() && contents.back().contains("role") &&
            contents.back()["role"].is_string() &&
            contents.back()["role"].get<std::string>() == role) {
            contents.back()["parts"].push_back({ { "text", text } });
            return;
        }
        nlohmann::json parts = nlohmann::json::array();
        parts.push_back({ { "text", text } });
        contents.push_back({ { "role", role }, { "parts", std::move(parts) } });
    };

    for (const ChatMessage& message : request.messages) {
        if (message.role == Role::System) {
            if (!system.empty()) {
                system += "\n\n";
            }
            system += message.content;
            continue;
        }
        appendMessage(message.role == Role::Assistant ? "model" : "user", message.content);
    }

    if (contents.empty()) {
        throw std::invalid_argument("The request contains no user or assistant messages.");
    }

    nlohmann::json generationConfig = nlohmann::json::object();
    if (request.temperature.has_value()) {
        generationConfig["temperature"] = *request.temperature;
    }
    if (request.maxTokens.has_value()) {
        generationConfig["maxOutputTokens"] = *request.maxTokens;
    }

    nlohmann::json body;
    if (!system.empty()) {
        nlohmann::json systemParts = nlohmann::json::array();
        systemParts.push_back({ { "text", system } });
        body["systemInstruction"] = { { "parts", std::move(systemParts) } };
    }

    // Include userContext (personalization + attachments + summary) when
    // enabled. This respects the five per-request context controls and ensures
    // the serialized payload matches the ContextBuildResult that will be sent
    // to the AI engine. The userContext content is: personalization (if toggle
    // on), attachments DOC_START/DOCEND delimited (if toggle on), and summary
    // SUMMARY_START/SUMMARY_END delimited (if toggle on). System instructions
    // and the current user prompt are excluded because they are already placed
    // in the system instruction and current prompt message respectively.
    if (!request.userContext.empty()) {
        // Append userContext as a user message part to avoid duplicating
        // content that is already in the system instruction or the current
        // prompt. The userContext contains only personalization, attachments,
        // and summary — distinct from the system instruction and current prompt.
        nlohmann::json userPart;
        userPart["text"] = request.userContext;
        // Merge with existing user message if present; otherwise create new.
        if (!contents.empty() && contents.back().contains("role") &&
            contents.back()["role"].is_string() &&
            contents.back()["role"].get<std::string>() == "user") {
            contents.back()["parts"].push_back(std::move(userPart));
        } else {
            contents.push_back({ { "role", "user" }, { "parts", { { "text", request.userContext } } } });
        }
    }

    // Image inputs as inline_data parts on the current user turn.
    if (!request.images.empty()) {
        if (!supportsImageForModel(request.model)) {
            throw std::invalid_argument(
                "The selected Gemini model does not support image input.");
        }
        if (request.images.size() > kMaxImagesPerRequest) {
            throw std::invalid_argument("Too many images in one request.");
        }
        int target = -1;
        for (int i = static_cast<int>(contents.size()) - 1; i >= 0; --i) {
            if (contents[static_cast<size_t>(i)].value("role", std::string()) == "user") {
                target = i;
                break;
            }
        }
        if (target < 0) {
            contents.push_back({ { "role", "user" }, { "parts", nlohmann::json::array() } });
            target = static_cast<int>(contents.size()) - 1;
        }
        for (const ImageAttachment& image : request.images) {
            std::string imageError;
            if (!validateImagePayload(image.mimeType, image.bytes.size(), &imageError)) {
                throw std::invalid_argument(imageError);
            }
            // Documented Gemini inline image media types (BMP is not one).
            if (image.mimeType != "image/png" && image.mimeType != "image/jpeg" &&
                image.mimeType != "image/webp") {
                throw std::invalid_argument(
                    "Gemini accepts PNG, JPEG or WebP images.");
            }
            contents[static_cast<size_t>(target)]["parts"].push_back(
                { { "inline_data", { { "mime_type", image.mimeType },
                                     { "data", base64Encode(image.bytes) } } } });
        }
    }

    // Provider-specific extras (for example safetySettings or thinkingConfig).
    // Core fields and core generation limits stay protected.
    body["contents"] = std::move(contents);
    if (request.providerOptions.is_object()) {        for (auto it = request.providerOptions.begin(); it != request.providerOptions.end(); ++it) {
            const std::string& key = it.key();
            if (key == "contents" || key == "systemInstruction") {
                continue;
            }
            if (key == "generationConfig") {
                if (it.value().is_object()) {
                    for (auto option = it.value().begin(); option != it.value().end(); ++option) {
                        if (option.key() == "temperature" || option.key() == "maxOutputTokens" ||
                            option.key() == "max_tokens") {
                            continue;
                        }
                        generationConfig[option.key()] = option.value();
                    }
                }
                continue;
            }
            if (key == "model" || key == "temperature" || key == "maxOutputTokens" ||
                key == "max_tokens") {
                continue;
            }
            body[key] = it.value();
        }
    }
    if (!generationConfig.empty()) {
        body["generationConfig"] = std::move(generationConfig);
    }

    HttpRequest http;
    http.url = streamEndpoint(m_config.endpointBase, request.model);
    http.method = L"POST";
    http.contentType = L"application/json";
    http.proxyMode = HttpProxyMode::System;
    http.headers.push_back(HttpHeader{ L"x-goog-api-key", std::wstring(apiKey.begin(), apiKey.end()) });
    http.headers.push_back(HttpHeader{ L"Accept", L"text/event-stream" });
    http.body = body.dump();
    return http;
}

std::unique_ptr<StreamSession> GeminiProvider::createSession(const Request& request) const
{
    return std::make_unique<GeminiStreamSession>(m_config.providerId, displayName(),
        request.model,
        [this](int status, std::string_view body) { return translateHttpError(status, body); });
}

ErrorInfo GeminiProvider::translateHttpError(int status, std::string_view body) const
{
    ErrorInfo error;
    error.httpStatus = status;
    error.detail = "HTTP " + std::to_string(status);
    const std::string providerStatus = readErrorStatus(body);
    if (!providerStatus.empty()) {
        error.detail += " (" + providerStatus + ")";
    }

    switch (status) {
    case 400:
    case 404:
    case 413:
    case 422:
        error.category = ErrorCategory::Provider;
        error.userMessage = "Gemini could not use this request. Check the model and settings.";
        break;
    case 401:
    case 403:
        error.category = ErrorCategory::InvalidApiKey;
        error.userMessage = "Google Gemini rejected the API key.";
        break;
    case 429:
        error.category = ErrorCategory::RateLimit;
        error.userMessage = "Google Gemini is rate limiting requests. Try again shortly.";
        error.retryable = true;
        break;
    default:
        error.category = ErrorCategory::Provider;
        error.retryable = status >= 500;
        error.userMessage = status >= 500
            ? "The Google Gemini service reported an error. Try again later."
            : "Google Gemini returned an error.";
        break;
    }
    return error;
}

std::vector<std::string> GeminiProvider::knownModels() const
{
    // Official Gemini API ids current on 2026-12-10. Availability depends on
    // the account; the model selector also accepts custom ids.
    return {
        "gemini-4-hydrogen",
        "gemini-4-neon",
        "gemini-4-carbon",
        "gemini-3.8-flash",
        "gemini-3.6-flash",
        "gemini-3.5-flash-lite"
    };
}

} // namespace answered::ai
