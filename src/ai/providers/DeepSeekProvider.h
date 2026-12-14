#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "ai/providers/OpenAiProvider.h"

namespace answered::ai {

// DeepSeek provider (https://api.deepseek.com/chat/completions).
//
// Verified against the official DeepSeek API documentation (api-docs.deepseek.com,
// checked 2026-12-10): the Chat Completions API is OpenAI-compatible, uses
// Bearer authentication, supports max_tokens, temperature, stream and
// stream_options.include_usage (usage rides on the last content chunk - no
// separate usage-only chunk), and terminates streams with data: [DONE].
//
// Documented differences isolated here:
// - HTTP 402 (Payment Required) is used for insufficient balance.
// - Models are DeepSeek's (deepseek-flash, deepseek-v4-pro); thinking mode is
//   on by default and its reasoning_content deltas are ignored by the shared
//   parser (only choices[].delta.content is rendered). Extra provider options
//   such as {"thinking":{"type":"disabled"}} can be passed through.
class DeepSeekProvider : public OpenAiProvider
{
public:
    DeepSeekProvider();
    explicit DeepSeekProvider(Config config);
    ~DeepSeekProvider() override = default;

    std::vector<std::string> knownModels() const override;

    // DeepSeek Chat models integrated here are text-only.
    bool supportsImageForModel(const std::string&) const override { return false; }
    ProviderCapabilities capabilities() const override
    {
        ProviderCapabilities c = OpenAiProvider::capabilities();
        c.supportsImage = false;
        return c;
    }

    ErrorInfo translateHttpError(int status, std::string_view body) const override;
};

} // namespace answered::ai
