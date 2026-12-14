#include "pch.h"
#include "ai/providers/OllamaProvider.h"

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <functional>
#include <stdexcept>
#include <utility>

#include "core/Utf8.h"
#include "ai/ImagePayload.h"

namespace answered::ai {

namespace {

std::wstring toLower(std::wstring value)
{
    for (wchar_t& ch : value) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return value;
}

std::wstring normalizeBaseUrl(std::wstring url)
{
    while (!url.empty() && url.back() == L'/') {
        url.pop_back();
    }
    return url;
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

class OllamaStreamSession : public StreamSession
{
public:
    using HttpErrorMapper = std::function<ErrorInfo(int, std::string_view)>;

    OllamaStreamSession(std::string providerName, HttpErrorMapper errorMapper)
        : m_providerName(std::move(providerName))
        , m_errorMapper(std::move(errorMapper))
    {
    }

    void onResponseHead(int status, const std::string& contentType,
                        std::vector<StreamEvent>& events) override
    {
        if (m_failed || status < 200 || status >= 300) {
            return;
        }
        const std::string lower = [&contentType] {
            std::string value = contentType;
            for (char& ch : value) {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            return value;
        }();
        if (!lower.empty() && lower.find("ndjson") == std::string::npos &&
            lower.find("json") == std::string::npos &&
            lower.find("event-stream") == std::string::npos) {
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
        m_buffer.append(bytes);
        size_t newline = 0;
        while ((newline = m_buffer.find('\n')) != std::string::npos) {
            const std::string line = m_buffer.substr(0, newline);
            m_buffer.erase(0, newline + 1);
            handleLine(line, events);
            if (m_failed) {
                return;
            }
        }
    }

    void onComplete(std::vector<StreamEvent>& events) override
    {
        if (m_failed) {
            return;
        }
        // Some servers omit the trailing newline on the final object.
        if (!m_buffer.empty()) {
            const std::string remainder = std::move(m_buffer);
            m_buffer.clear();
            handleLine(remainder, events);
            if (m_failed) {
                return;
            }
        }
        if (!m_done && m_finishReason.empty()) {
            fail(ErrorInfo{ ErrorCategory::InvalidResponse,
                m_providerName + " ended the stream unexpectedly.",
                "no done marker" }, events);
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
            : ErrorInfo{ ErrorCategory::Provider,
                m_providerName + " returned an error.", "HTTP " + std::to_string(status), status };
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
            error.userMessage = "The Ollama request timed out.";
            error.retryable = true;
            break;
        case ErrorCategory::Network:
            error.userMessage =
                "Ollama could not be reached. Start the local Ollama server and check the URL.";
            error.retryable = true;
            break;
        default:
            error.userMessage = "The request to Ollama failed.";
            break;
        }
        fail(error, events);
    }

    void setRequestInfo(std::string providerId, std::string model)
    {
        m_providerId = std::move(providerId);
        m_model = std::move(model);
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

    void handleLine(const std::string& rawLine, std::vector<StreamEvent>& events)
    {
        if (m_failed) {
            return;
        }
        const std::string line = trimAscii(rawLine);
        if (line.empty()) {
            return;
        }

        nlohmann::json json;
        try {
            json = nlohmann::json::parse(line);
        } catch (...) {
            fail(ErrorInfo{ ErrorCategory::InvalidResponse,
                m_providerName + " sent a malformed streaming response.",
                "invalid JSON line" }, events);
            return;
        }

        if (json.contains("error")) {
            // The error string is provider response content; it is never copied
            // into the structured detail.
            fail(ErrorInfo{ ErrorCategory::Provider,
                m_providerName + " reported an error while streaming.",
                "provider error" }, events);
            return;
        }

        if (json.contains("message") && json["message"].is_object()) {
            const nlohmann::json& message = json["message"];
            if (message.contains("content") && message["content"].is_string()) {
                std::string content = message["content"].get<std::string>();
                if (!content.empty()) {
                    m_text += content;
                    events.push_back(StreamTextDelta{ 0, std::move(content) });
                }
            }
        }

        if (json.contains("done") && json["done"].is_boolean() && json["done"].get<bool>()) {
            m_done = true;
            if (json.contains("done_reason") && json["done_reason"].is_string()) {
                m_finishReason = json["done_reason"].get<std::string>();
            }
            const bool hasPrompt = json.contains("prompt_eval_count") &&
                json["prompt_eval_count"].is_number_integer();
            const bool hasCompletion = json.contains("eval_count") &&
                json["eval_count"].is_number_integer();
            if (hasPrompt) {
                m_usage.promptTokens = json["prompt_eval_count"].get<int>();
            }
            if (hasCompletion) {
                m_usage.completionTokens = json["eval_count"].get<int>();
            }
            if (hasPrompt && hasCompletion) {
                m_usage.totalTokens = *m_usage.promptTokens + *m_usage.completionTokens;
            }
        }
    }

    std::string m_providerName;
    HttpErrorMapper m_errorMapper;
    std::string m_providerId;
    std::string m_model;
    std::string m_buffer;
    std::string m_text;
    std::string m_finishReason;
    Usage m_usage;
    bool m_done{false};
    bool m_failed{false};
};

} // namespace

OllamaProvider::OllamaProvider()
    : OllamaProvider(Config{})
{
}

OllamaProvider::OllamaProvider(Config config)
    : m_config(std::move(config))
    , m_baseUrl(m_config.baseUrl)
{
}

ProviderCapabilities OllamaProvider::capabilities() const
{
    ProviderCapabilities capabilities;
    capabilities.streaming = true;
    capabilities.requiresApiKey = false;
    capabilities.supportsSystemInstruction = true;
    capabilities.supportsTemperature = true;
    capabilities.supportsMaxTokens = true;
    // Vision depends entirely on the locally installed model.
    capabilities.supportsImage = true;
    return capabilities;
}

bool OllamaProvider::supportsImageForModel(const std::string& model) const
{
    std::string lower = model;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    static const char* const kVisionPrefixes[] = {
        "llava", "bakllava", "moondream", "minicpm-v", "llama3.2-vision",
        "gemma3", "qwen2.5vl", "qwen2.5-vl", "qwen3-vl"
    };
    for (const char* prefix : kVisionPrefixes) {
        if (lower.rfind(prefix, 0) == 0) {
            return true;
        }
    }
    return false;
}

void OllamaProvider::setBaseUrl(const std::wstring& baseUrl)
{
    std::lock_guard<std::mutex> lock(m_urlMutex);
    m_baseUrl = normalizeBaseUrl(baseUrl);
}

std::wstring OllamaProvider::baseUrl() const
{
    std::lock_guard<std::mutex> lock(m_urlMutex);
    return m_baseUrl;
}

bool OllamaProvider::isValidBaseUrl(const std::wstring& url, std::wstring* reason)
{
    auto reject = [reason](const wchar_t* message) {
        if (reason != nullptr) {
            *reason = message;
        }
        return false;
    };

    if (url.empty()) {
        return reject(L"the URL is empty");
    }
    if (url.find_first_of(L" \t\r\n") != std::wstring::npos) {
        return reject(L"the URL contains whitespace");
    }

    const std::wstring lower = toLower(url);
    size_t schemeLength = 0;
    if (lower.rfind(L"http://", 0) == 0) {
        schemeLength = 7;
    } else if (lower.rfind(L"https://", 0) == 0) {
        schemeLength = 8;
    } else {
        return reject(L"only http:// and https:// are supported");
    }

    const std::wstring remainder = url.substr(schemeLength);
    const size_t pathStart = remainder.find(L'/');
    const std::wstring host = remainder.substr(0, pathStart);
    if (host.empty()) {
        return reject(L"the server host is missing");
    }
    if (reason != nullptr) {
        reason->clear();
    }
    return true;
}

std::wstring OllamaProvider::chatEndpoint(const std::wstring& baseUrl)
{
    return normalizeBaseUrl(baseUrl) + L"/api/chat";
}

std::wstring OllamaProvider::tagsEndpoint(const std::wstring& baseUrl)
{
    return normalizeBaseUrl(baseUrl) + L"/api/tags";
}

HttpRequest OllamaProvider::buildRequest(const Request& request, const std::string&) const
{
    if (request.model.empty()) {
        throw std::invalid_argument("No model is selected.");
    }
    if (request.messages.empty()) {
        throw std::invalid_argument("The request contains no messages.");
    }

    const std::wstring base = baseUrl();
    std::wstring reason;
    if (!isValidBaseUrl(base, &reason)) {
        throw std::invalid_argument("Invalid Ollama server URL: " + answered::to_utf8(reason));
    }

    nlohmann::json messages = nlohmann::json::array();
    if (!request.systemInstructions.empty()) {
        messages.push_back({ { "role", "system" }, { "content", request.systemInstructions } });
    }
    for (const ChatMessage& message : request.messages) {
        const char* role = "user";
        if (message.role == Role::Assistant) {
            role = "assistant";
        } else if (message.role == Role::System) {
            role = "system";
        }
        messages.push_back({ { "role", role }, { "content", message.content } });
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
        messages.push_back({ { "role", "user" },
            { "content", request.userContext } });
    }

    // Image inputs use Ollama's native per-message "images" array (base64
    // without a data URL). Only vision-capable local models may receive them.
    if (!request.images.empty()) {
        if (!supportsImageForModel(request.model)) {
            throw std::invalid_argument(
                "The selected Ollama model does not support image input.");
        }
        if (request.images.size() > kMaxImagesPerRequest) {
            throw std::invalid_argument("Too many images in one request.");
        }
        int target = -1;
        for (int i = static_cast<int>(messages.size()) - 1; i >= 0; --i) {
            if (messages[static_cast<size_t>(i)].value("role", std::string()) == "user") {
                target = i;
                break;
            }
        }
        if (target < 0) {
            messages.push_back({ { "role", "user" }, { "content", "" } });
            target = static_cast<int>(messages.size()) - 1;
        }
        nlohmann::json encoded = nlohmann::json::array();
        for (const ImageAttachment& image : request.images) {
            std::string imageError;
            if (!validateImagePayload(image.mimeType, image.bytes.size(), &imageError)) {
                throw std::invalid_argument(imageError);
            }
            encoded.push_back(base64Encode(image.bytes));
        }
        messages[static_cast<size_t>(target)]["images"] = std::move(encoded);
    }

    nlohmann::json options = nlohmann::json::object();
    if (request.temperature.has_value()) {
        options["temperature"] = *request.temperature;
    }
    if (request.maxTokens.has_value()) {
        // Ollama's documented output-limit option.
        options["num_predict"] = *request.maxTokens;
    }

    nlohmann::json body;
    body["model"] = request.model;
    body["messages"] = std::move(messages);
    body["stream"] = true;

    // Provider-specific extras. Core fields stay protected.
    if (request.providerOptions.is_object()) {
        for (auto it = request.providerOptions.begin(); it != request.providerOptions.end(); ++it) {
            const std::string& key = it.key();
            if (key == "options" && it.value().is_object()) {
                for (auto option = it.value().begin(); option != it.value().end(); ++option) {
                    options[option.key()] = option.value();
                }
                continue;
            }
            if (key == "model" || key == "messages" || key == "stream" || key == "options") {
                continue;
            }
            body[key] = it.value();
        }
    }
    if (!options.empty()) {
        body["options"] = std::move(options);
    }

    HttpRequest http;
    http.url = chatEndpoint(base);
    http.method = L"POST";
    http.contentType = L"application/json";
    // Local inference must bypass any system proxy configured for cloud calls.
    http.proxyMode = HttpProxyMode::Direct;
    http.headers.push_back(HttpHeader{ L"Accept", L"application/x-ndjson" });
    http.body = body.dump();
    return http;
}

std::unique_ptr<StreamSession> OllamaProvider::createSession(const Request& request) const
{
    auto session = std::make_unique<OllamaStreamSession>(displayName(),
        [this](int status, std::string_view body) { return translateHttpError(status, body); });
    session->setRequestInfo(m_config.providerId, request.model);
    return session;
}

ErrorInfo OllamaProvider::translateHttpError(int status, std::string_view) const
{
    ErrorInfo error;
    error.httpStatus = status;
    error.detail = "HTTP " + std::to_string(status);

    switch (status) {
    case 400:
    case 422:
        error.category = ErrorCategory::Provider;
        error.userMessage = "Ollama could not use this request. Check the model and options.";
        break;
    case 404:
        error.category = ErrorCategory::Provider;
        error.userMessage = "The Ollama model was not found. Pull it first, then try again.";
        break;
    case 401:
    case 403:
        error.category = ErrorCategory::Provider;
        error.userMessage = "The Ollama server rejected the request.";
        break;
    case 429:
        error.category = ErrorCategory::RateLimit;
        error.userMessage = "The Ollama server is busy. Try again shortly.";
        error.retryable = true;
        break;
    default:
        error.category = ErrorCategory::Provider;
        error.retryable = status >= 500;
        error.userMessage = status >= 500
            ? "The Ollama server reported an error. Try again later."
            : "Ollama returned an error.";
        break;
    }
    return error;
}

std::vector<std::string> OllamaProvider::discoverModels(std::string* error, int timeoutMs) const
{
    std::vector<std::string> models;

    const std::wstring base = baseUrl();
    if (!isValidBaseUrl(base, nullptr)) {
        if (error != nullptr) {
            *error = "Invalid Ollama server URL";
        }
        return models;
    }

    HttpRequest request;
    request.url = tagsEndpoint(base);
    request.method = L"GET";
    request.contentType.clear();
    request.proxyMode = HttpProxyMode::Direct;

    CancellationToken token;
    HttpTimeouts timeouts;
    timeouts.receiveMs = std::max(timeoutMs, 500);
    timeouts.connectMs = std::min(std::max(timeoutMs, 500), 10000);

    int status = 0;
    std::string body;
    constexpr size_t kMaxBody = 1024 * 1024;
    const HttpResult result = HttpClient::perform(request, token, timeouts,
        [&status](const HttpResponseHead& head) {
            status = head.status;
            return true;
        },
        [&body](std::string_view chunk) {
            if (body.size() < kMaxBody) {
                body.append(chunk.substr(0, kMaxBody - body.size()));
            }
            return true;
        });

    if (result.outcome != HttpOutcome::Ok) {
        if (error != nullptr) {
            *error = "The Ollama server could not be reached";
        }
        return models;
    }
    if (status != 200) {
        if (error != nullptr) {
            *error = "Ollama returned HTTP " + std::to_string(status);
        }
        return models;
    }

    try {
        const nlohmann::json json = nlohmann::json::parse(body);
        if (json.contains("models") && json["models"].is_array()) {
            for (const nlohmann::json& item : json["models"]) {
                std::string name;
                if (item.contains("name") && item["name"].is_string()) {
                    name = item["name"].get<std::string>();
                } else if (item.contains("model") && item["model"].is_string()) {
                    name = item["model"].get<std::string>();
                }
                if (!name.empty() &&
                    std::find(models.begin(), models.end(), name) == models.end()) {
                    models.push_back(std::move(name));
                }
            }
        }
    } catch (...) {
        if (error != nullptr) {
            *error = "Ollama returned an invalid model list";
        }
        return {};
    }

    if (models.empty() && error != nullptr) {
        *error = "No local models installed";
    }
    return models;
}

} // namespace answered::ai
