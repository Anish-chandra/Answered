#pragma once

#include <cctype>
#include <string>
#include <vector>

#include "ai/providers/OpenAiProvider.h"

namespace answered::ai {

// Z.ai (GLM) provider (https://api.z.ai/api/paas/v4/chat/completions).
//
// Verified against the official Z.ai developer documentation
// (docs.z.ai, Chat Completion / Introduction, checked 2026-12-10):
// - Endpoint: POST https://api.z.ai/api/paas/v4/chat/completions
// - Auth: Authorization: Bearer <key>
// - OpenAI-shaped messages (system/user/assistant), temperature [0,1],
//   max_tokens (1..131072), streaming terminated by data: [DONE]
// - Usage: prompt_tokens / completion_tokens / total_tokens when present
// - finish_reason: stop, tool_calls, length, sensitive,
//   model_context_window_exceeded, network_error
// - stream_options / include_usage are NOT documented for this API, so they
//   are deliberately not sent.
//
// Request building and SSE parsing are reused from OpenAiProvider; only the
// documented differences are isolated here (endpoint, model ids and the
// decision not to send the undocumented stream_options field).
class ZaiProvider : public OpenAiProvider
{
public:
    ZaiProvider();
    // Custom configuration (tests, alternate endpoint).
    explicit ZaiProvider(Config config);
    ~ZaiProvider() override = default;

    std::vector<std::string> knownModels() const override;

    // Only the GLM-4V family documents image input.
    bool supportsImageForModel(const std::string& model) const override
    {
        std::string lower = model;
        for (char& ch : lower) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        return lower.rfind("glm-4v", 0) == 0;
    }

protected:
    // stream_options.include_usage is not part of the documented Z.ai request
    // schema; sending unsupported fields is avoided.
    bool supportsStreamUsage() const override { return false; }

    // GLM-4V documents PNG and JPEG image input.
    bool acceptsImageMime(const std::string& mimeType) const override
    {
        return mimeType == "image/png" || mimeType == "image/jpeg";
    }
};

} // namespace answered::ai
