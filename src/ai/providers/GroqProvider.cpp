#include "pch.h"
#include "ai/providers/GroqProvider.h"

#include <utility>

namespace answered::ai {

GroqProvider::GroqProvider()
    : OpenAiProvider(Config{
        "groq",
        "Groq",
        L"https://api.groq.com/openai/v1/chat/completions",
        "llama-3.3-70b-versatile" })
{
}

GroqProvider::GroqProvider(Config config)
    : OpenAiProvider(std::move(config))
{
}

std::vector<std::string> GroqProvider::knownModels() const
{
    // Suggested identifiers only. Availability depends on the Groq account and
    // is confirmed by the API, never by this list; custom ids can be typed in
    // the model selector.
    return { "llama-3.3-70b-versatile", "openai/gpt-oss-20b" };
}

} // namespace answered::ai
