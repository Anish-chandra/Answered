#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "ai/AiProvider.h"

namespace answered::ai {

// OpenAI Chat Completions provider.
//
// The endpoint, provider id and display name are configurable so the same
// adapter can later serve OpenAI-compatible APIs, but only OpenAI is
// registered in this phase.
class OpenAiProvider : public Provider
{
public:
    struct Config {
        std::string providerId{"openai"};
        std::string displayName{"OpenAI"};
        std::wstring endpoint{L"https://api.openai.com/v1/chat/completions"};
        std::string defaultModel{"gpt-4o-mini"};
    };

    explicit OpenAiProvider(Config config = {});
    ~OpenAiProvider() override = default;

    const char* id() const override { return m_config.providerId.c_str(); }
    const char* displayName() const override { return m_config.displayName.c_str(); }
    ProviderCapabilities capabilities() const override;
    bool supportsImageForModel(const std::string& model) const override;

    HttpRequest buildRequest(const Request& request, const std::string& apiKey) const override;
    std::unique_ptr<StreamSession> createSession(const Request& request) const override;

    ErrorInfo translateHttpError(int status, std::string_view body) const override;

    std::vector<std::string> knownModels() const override;
    const std::string& defaultModel() const { return m_config.defaultModel; }

    // Shared mapping used by both translateHttpError and the stream session.
    // providerName is only used to phrase the user-facing messages.
    static ErrorInfo mapHttpError(int status, std::string_view body,
                                  const std::string& providerName = "OpenAI");

protected:
    // Compatibility hooks for OpenAI-compatible services. Not every service
    // supports every OpenAI parameter, so each adapter can opt out or rename
    // fields without duplicating the request/stream implementation.
    virtual bool supportsStreamUsage() const { return true; }
    virtual const char* maxTokensField() const { return "max_tokens"; }

    // Documented image media types for this provider. Cloud vision APIs do
    // not all accept the same formats (BMP is not accepted by OpenAI).
    virtual bool acceptsImageMime(const std::string& mimeType) const
    {
        return mimeType == "image/png" || mimeType == "image/jpeg" ||
               mimeType == "image/webp" || mimeType == "image/gif";
    }
    virtual void customizeBody(nlohmann::json& body, const Request& request) const
    {
        (void)body;
        (void)request;
    }

private:
    Config m_config;
};

} // namespace answered::ai
