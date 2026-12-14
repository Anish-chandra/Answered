#pragma once

#include <optional>
#include <string>
#include <vector>

#include "ai/AiProviderRegistry.h"
#include "core/ConfigManager.h"

namespace answered {

// Centralized AI generation rules (Phase 9F-C). No provider-specific limits
// are invented here: provider support flags come from ProviderCapabilities.
struct AiGenerationLimits
{
    static constexpr double kMinTemperature = 0.0;
    static constexpr double kMaxTemperature = 2.0;
    static constexpr double kDefaultTemperature = 0.5;
    static constexpr int kMaxOutputTokens = 1000000;
};

// Effective settings for one request, resolved from (highest first):
//   1. explicit per-request overrides (the Assistant's session controls)
//   2. per-conversation overrides stored on the conversation
//   3. global defaults from ConfigManager
// Provider/model come from the conversation first, then the global default,
// validated against the registered providers with a VISIBLE fallback.
struct EffectiveAiSettings
{
    std::string providerId;
    std::string modelId;
    std::optional<double> temperature;
    std::optional<int> maxTokens;

    bool providerFallback{false};
    bool modelFallback{false};
    std::string providerNote; // non-secret explanation ("" when no fallback)
    std::string modelNote;    // non-secret explanation ("" when no fallback)
    std::vector<std::string> warnings; // dropped/invalid values, non-secret
};

// Validates a temperature value. Returns the value when valid, otherwise
// nullopt and fills `error` with a user-facing explanation.
std::optional<double> validateTemperature(double value, std::string* error);

// Validates a maximum output token value. 0 means "provider default" and
// returns nullopt without an error. Negative or oversized values are
// invalid.
std::optional<int> validateMaxOutputTokens(int value, std::string* error);

// Resolves the effective settings. `conversation` may be null (new request
// without a conversation). Explicit request overrides may be empty.
EffectiveAiSettings resolveEffectiveAiSettings(
    const SettingsData& global,
    const ai::Conversation* conversation,
    const ai::ProviderRegistry& registry,
    std::optional<double> requestTemperature = std::nullopt,
    std::optional<int> requestMaxTokens = std::nullopt);

} // namespace answered
