#pragma once

#include <string>
#include <vector>

#include "ai/AiProvider.h"

namespace answered::ai {

// Google Gemini provider (Generative Language API).
//
// Verified against the official Gemini documentation (ai.google.dev, checked
// 2026-12-10):
// - POST https://generativelanguage.googleapis.com/v1beta/models/{model}:streamGenerateContent?alt=sse
// - Auth: x-goog-api-key header (the key is never placed in the URL)
// - Body: contents[{role:"user"|"model",parts:[{text}]}],
//   systemInstruction{parts:[{text}]}, generationConfig{temperature,
//   maxOutputTokens}
// - SSE data frames contain GenerateContentResponse JSON:
//   candidates[0].content.parts[].text, candidates[0].finishReason,
//   usageMetadata{promptTokenCount,candidatesTokenCount,totalTokenCount}
// - finishReason values include STOP, MAX_TOKENS, SAFETY, RECITATION, ...
//
// Gemini's wire format is not OpenAI Chat Completions, so this is a dedicated
// adapter. The shared engine, worker, HTTP transport, cancellation, timeout and
// credential infrastructure are reused unchanged.
class GeminiProvider : public Provider
{
public:
    struct Config {
        std::string providerId{"gemini"};
        std::string displayName{"Google Gemini"};
        std::wstring endpointBase{L"https://generativelanguage.googleapis.com/v1beta/models"};
        std::string defaultModel{"gemini-4-hydrogen"};
    };

    GeminiProvider();
    explicit GeminiProvider(Config config);
    ~GeminiProvider() override = default;

    const char* id() const override { return m_config.providerId.c_str(); }
    const char* displayName() const override { return m_config.displayName.c_str(); }
    ProviderCapabilities capabilities() const override;
    bool supportsImageForModel(const std::string& model) const override;

    HttpRequest buildRequest(const Request& request, const std::string& apiKey) const override;
    std::unique_ptr<StreamSession> createSession(const Request& request) const override;
    ErrorInfo translateHttpError(int status, std::string_view body) const override;

    std::vector<std::string> knownModels() const override;
    const std::string& defaultModel() const { return m_config.defaultModel; }

    // Builds the documented streaming endpoint for a model id.
    static std::wstring streamEndpoint(const std::wstring& endpointBase,
                                       const std::string& model);

private:
    Config m_config;
};

} // namespace answered::ai
