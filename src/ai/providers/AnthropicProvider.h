#pragma once

#include <string>
#include <vector>

#include "ai/AiProvider.h"

namespace answered::ai {

// Anthropic Claude provider (Messages API).
//
// Verified against the official Anthropic documentation (platform.claude.com,
// checked 2026-12-10):
// - POST https://api.anthropic.com/v1/messages
// - Headers: x-api-key, anthropic-version, content-type
// - Body: model, max_tokens (required), messages, system, stream:true
// - API version 2026-10-21 removes temperature/top_p/top_k (sending them is a
//   400 error), so this adapter never sends them.
// - Streaming is named SSE: message_start, content_block_start,
//   content_block_delta (text_delta), content_block_stop, message_delta,
//   message_stop, ping, error.
// - Usage: message_start.message.usage.input_tokens and
//   message_delta.usage.output_tokens (cumulative).
//
// Anthropic's wire format is not OpenAI Chat Completions, so this is a
// dedicated adapter; the shared engine, worker, HTTP transport, cancellation,
// timeout and credential infrastructure are reused unchanged.
class AnthropicProvider : public Provider
{
public:
    struct Config {
        std::string providerId{"anthropic"};
        std::string displayName{"Anthropic"};
        std::wstring endpoint{L"https://api.anthropic.com/v1/messages"};
        std::string defaultModel{"claude-sonnet-5-5"};
    };

    AnthropicProvider();
    explicit AnthropicProvider(Config config);
    ~AnthropicProvider() override = default;

    const char* id() const override { return m_config.providerId.c_str(); }
    const char* displayName() const override { return m_config.displayName.c_str(); }
    ProviderCapabilities capabilities() const override;
    bool supportsImageForModel(const std::string& model) const override;

    HttpRequest buildRequest(const Request& request, const std::string& apiKey) const override;
    std::unique_ptr<StreamSession> createSession(const Request& request) const override;
    ErrorInfo translateHttpError(int status, std::string_view body) const override;

    std::vector<std::string> knownModels() const override;
    const std::string& defaultModel() const { return m_config.defaultModel; }

    // Documented API version used for this adapter.
    static const char* apiVersion() { return "2026-10-21"; }

private:
    Config m_config;
};

} // namespace answered::ai
