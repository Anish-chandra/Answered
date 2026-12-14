#include "pch.h"
#include "ai/providers/ZaiProvider.h"

#include <utility>

namespace answered::ai {

ZaiProvider::ZaiProvider()
    : OpenAiProvider(Config{
        "zai",
        "Z.ai (GLM)",
        L"https://api.z.ai/api/paas/v4/chat/completions",
        "glm-5.4" })
{
}

ZaiProvider::ZaiProvider(Config config)
    : OpenAiProvider(std::move(config))
{
}

std::vector<std::string> ZaiProvider::knownModels() const
{
    // Identifiers listed in the official Chat Completion schema (2026-12-10).
    // Availability depends on the account and is confirmed by the API; custom
    // ids can be typed in the model selector.
    return { "glm-5.4", "glm-5.3", "glm-5.3-flash", "glm-5.2", "glm-5.1", "glm-4.6" };
}

} // namespace answered::ai
