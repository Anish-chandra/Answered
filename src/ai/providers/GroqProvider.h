#pragma once

#include <string>
#include <vector>

#include "ai/providers/OpenAiProvider.h"

namespace answered::ai {

// Groq provider (https://api.groq.com/openai/v1/chat/completions).
//
// Groq exposes an OpenAI-compatible Chat Completions API, so the OpenAI
// adapter's request construction and SSE streaming are reused unchanged. Only
// documented Groq differences are isolated here:
// - max_completion_tokens is used instead of max_tokens (Groq's current
//   documented field for output limits).
// - stream_options.include_usage is supported (usage arrives in a final chunk
//   with an empty choices array), so no opt-out is needed.
// - Error mapping reuses the generic OpenAI-compatible mapping with the
//   "Groq" display name.
class GroqProvider : public OpenAiProvider
{
public:
    GroqProvider();
    // Custom configuration (tests, alternate endpoints). The default
    // constructor uses the production Groq endpoint.
    explicit GroqProvider(Config config);
    ~GroqProvider() override = default;

    std::vector<std::string> knownModels() const override;

    // No documented image input for the Groq models integrated here.
    bool supportsImageForModel(const std::string&) const override { return false; }
    ProviderCapabilities capabilities() const override
    {
        ProviderCapabilities c = OpenAiProvider::capabilities();
        c.supportsImage = false;
        return c;
    }

protected:
    const char* maxTokensField() const override { return "max_completion_tokens"; }

    void customizeBody(nlohmann::json& body, const Request&) const override
    {
        if (!body.contains("top_p")) {
            body["top_p"] = 0.9;
        }
    }
};

} // namespace answered::ai
