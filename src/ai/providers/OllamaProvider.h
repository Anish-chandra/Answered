#pragma once

#include <mutex>
#include <string>
#include <vector>

#include "ai/AiProvider.h"

namespace answered::ai {

// Local Ollama provider (http://localhost:11434 by default).
//
// Verified against the official Ollama documentation (docs.ollama.com,
// checked 2026-12-10):
// - Chat: POST /api/chat with {model, messages, stream:true}
// - Streaming: newline-delimited JSON (application/x-ndjson); each object has
//   message.content and done:false; the final object has done:true plus
//   done_reason and prompt_eval_count / eval_count
// - Model discovery: GET /api/tags -> {models:[{name,...}]}
// - Local servers require no API key; local requests must not go to a cloud
//   service.
//
// Ollama's native API is not the OpenAI Chat Completions format, so this is a
// dedicated adapter. The shared engine, worker, cancellation, timeout and
// credential infrastructure are reused unchanged.
class OllamaProvider : public Provider
{
public:
    struct Config {
        std::string providerId{"ollama"};
        std::string displayName{"Ollama"};
        std::wstring baseUrl{L"http://localhost:11434"};
        std::string defaultModel;
    };

    OllamaProvider();
    explicit OllamaProvider(Config config);
    ~OllamaProvider() override = default;

    const char* id() const override { return m_config.providerId.c_str(); }
    const char* displayName() const override { return m_config.displayName.c_str(); }
    ProviderCapabilities capabilities() const override;

    // Vision depends on the installed local model (llava, moondream, ...).
    bool supportsImageForModel(const std::string& model) const override;

    // Local inference never requires a cloud API key.
    bool requiresApiKey() const override { return false; }

    HttpRequest buildRequest(const Request& request, const std::string& apiKey) const override;
    std::unique_ptr<StreamSession> createSession(const Request& request) const override;
    ErrorInfo translateHttpError(int status, std::string_view body) const override;

    // Models are discovered from the running server, not hard-coded.
    std::vector<std::string> knownModels() const override { return {}; }
    const std::string& defaultModel() const { return m_config.defaultModel; }

    // The local server URL can be changed at runtime from the UI. The URL is
    // guarded by a mutex because the worker thread reads it while the UI
    // thread may update it.
    void setBaseUrl(const std::wstring& baseUrl);
    std::wstring baseUrl() const;

    // Synchronously queries GET /api/tags on the configured server. The
    // caller is the UI thread; the request is a short local round-trip. On
    // failure returns an empty list and, when provided, a short reason in
    // `error` (never response content).
    std::vector<std::string> discoverModels(std::string* error = nullptr,
                                            int timeoutMs = 1500) const;

    static bool isValidBaseUrl(const std::wstring& url, std::wstring* reason = nullptr);
    static std::wstring chatEndpoint(const std::wstring& baseUrl);
    static std::wstring tagsEndpoint(const std::wstring& baseUrl);

private:
    Config m_config;
    mutable std::mutex m_urlMutex;
    std::wstring m_baseUrl;
};

} // namespace answered::ai
