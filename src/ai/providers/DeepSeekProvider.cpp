#include "pch.h"
#include "ai/providers/DeepSeekProvider.h"

#include <utility>

namespace answered::ai {

DeepSeekProvider::DeepSeekProvider()
    : OpenAiProvider(Config{
        "deepseek",
        "DeepSeek",
        L"https://api.deepseek.com/chat/completions",
        "deepseek-flash" })
{
}

DeepSeekProvider::DeepSeekProvider(Config config)
    : OpenAiProvider(std::move(config))
{
}

std::vector<std::string> DeepSeekProvider::knownModels() const
{
    // Suggested identifiers from the official documentation (2026-12-10).
    // Availability depends on the account and is confirmed by the API; custom
    // ids can be typed in the model selector.
    return { "deepseek-flash", "deepseek-v4-pro" };
}

ErrorInfo DeepSeekProvider::translateHttpError(int status, std::string_view body) const
{
    if (status == 402) {
        // DeepSeek reports an exhausted balance with HTTP 402.
        ErrorInfo error;
        error.category = ErrorCategory::Provider;
        error.httpStatus = status;
        error.userMessage = "The DeepSeek account has insufficient balance.";
        error.detail = "HTTP 402";
        error.retryable = false;
        return error;
    }
    return OpenAiProvider::translateHttpError(status, body);
}

} // namespace answered::ai
