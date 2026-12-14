#include "pch.h"
#include "core/AiSettingsResolver.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace answered {

std::optional<double> validateTemperature(double value, std::string* error)
{
    if (!std::isfinite(value)) {
        if (error) {
            *error = "Temperature must be a finite number.";
        }
        return std::nullopt;
    }
    if (value < AiGenerationLimits::kMinTemperature ||
        value > AiGenerationLimits::kMaxTemperature) {
        if (error) {
            *error = "Temperature must be between 0.0 and 2.0.";
        }
        return std::nullopt;
    }
    return value;
}

std::optional<int> validateMaxOutputTokens(int value, std::string* error)
{
    if (value == 0) {
        return std::nullopt; // provider default
    }
    if (value < 0 || value > AiGenerationLimits::kMaxOutputTokens) {
        if (error) {
            *error = "Maximum output tokens must be between 1 and 1000000.";
        }
        return std::nullopt;
    }
    return value;
}

EffectiveAiSettings resolveEffectiveAiSettings(
    const SettingsData& global,
    const ai::Conversation* conversation,
    const ai::ProviderRegistry& registry,
    std::optional<double> requestTemperature,
    std::optional<int> requestMaxTokens)
{
    EffectiveAiSettings out;

    // ---- Provider ---------------------------------------------------------
    const std::string conversationProvider =
        conversation != nullptr ? conversation->providerId : std::string{};
    const std::string globalProvider = answered::to_utf8(global.m_aiProvider);
    const std::string requestedProvider = !conversationProvider.empty()
        ? conversationProvider
        : globalProvider;
    const std::string providerSource = !conversationProvider.empty()
        ? "conversation"
        : "global default";

    const ai::Provider* provider = registry.find(requestedProvider);
    if (provider == nullptr) {
        provider = registry.defaultProvider();
        out.providerFallback = true;
        if (requestedProvider.empty()) {
            out.providerNote = "No default AI provider is configured.";
        } else {
            out.providerNote = "The " + providerSource + " provider '" +
                requestedProvider + "' is not available.";
        }
        if (provider != nullptr) {
            out.providerNote += std::string(" Falling back to '") +
                provider->id() + "'.";
        }
    }
    out.providerId = provider != nullptr ? provider->id() : requestedProvider;

    // ---- Model ------------------------------------------------------------
    const std::string conversationModel =
        conversation != nullptr ? conversation->modelId : std::string{};
    const std::string globalModel = answered::to_utf8(global.m_aiModel);
    std::string requestedModel = !conversationModel.empty()
        ? conversationModel
        : globalModel;
    const std::string modelSource = !conversationModel.empty()
        ? "conversation"
        : "global default";

    if (provider != nullptr) {
        const std::vector<std::string> known = provider->knownModels();
        const bool listed = std::find(known.begin(), known.end(), requestedModel) !=
            known.end();
        if (!requestedModel.empty() && !known.empty() && !listed) {
            out.modelFallback = true;
            out.modelNote = "The " + modelSource + " model '" + requestedModel +
                "' is not listed for provider '" + out.providerId + "'.";
            requestedModel = known.front();
            out.modelNote += " Falling back to '" + requestedModel + "'.";
        } else if (requestedModel.empty() && !known.empty()) {
            out.modelFallback = true;
            requestedModel = known.front();
            out.modelNote = "No model is configured; using '" + requestedModel +
                "' for provider '" + out.providerId + "'.";
        } else if (requestedModel.empty()) {
            out.modelNote = "No model is configured for provider '" +
                out.providerId + "'.";
        }
    }
    out.modelId = requestedModel;

    // ---- Temperature ------------------------------------------------------
    std::optional<double> temperature;
    std::string temperatureSource;
    if (requestTemperature.has_value()) {
        temperature = requestTemperature;
        temperatureSource = "request override";
    } else if (conversation != nullptr && conversation->temperature.has_value()) {
        temperature = conversation->temperature;
        temperatureSource = "conversation override";
    } else if (global.m_aiTemperatureEnabled) {
        temperature = global.m_aiTemperature;
        temperatureSource = "global default";
    }
    if (temperature.has_value()) {
        std::string error;
        const std::optional<double> validated = validateTemperature(*temperature, &error);
        if (!validated.has_value()) {
            out.warnings.push_back("The " + temperatureSource +
                " temperature was ignored: " + error);
            temperature = std::nullopt;
        } else {
            temperature = validated;
        }
    }
    // Centralized provider capability rule (e.g. Anthropic rejects
    // temperature by API contract - never sent, never invented per UI).
    if (provider != nullptr && temperature.has_value() &&
        !provider->capabilities().supportsTemperature) {
        out.warnings.push_back(std::string("Provider '") + provider->id() +
            "' does not support temperature; it was not applied.");
        temperature = std::nullopt;
    }
    out.temperature = temperature;

    // ---- Maximum output tokens -------------------------------------------
    std::optional<int> maxTokens;
    std::string maxSource;
    if (requestMaxTokens.has_value()) {
        maxTokens = requestMaxTokens;
        maxSource = "request override";
    } else if (conversation != nullptr && conversation->maxTokens.has_value()) {
        maxTokens = conversation->maxTokens;
        maxSource = "conversation override";
    } else if (global.m_aiMaxTokens > 0) {
        maxTokens = global.m_aiMaxTokens;
        maxSource = "global default";
    }
    if (maxTokens.has_value()) {
        std::string error;
        const std::optional<int> validated = validateMaxOutputTokens(*maxTokens, &error);
        if (!validated.has_value()) {
            if (!error.empty()) {
                out.warnings.push_back("The " + maxSource +
                    " maximum output token value was ignored: " + error);
            }
            maxTokens = std::nullopt;
        } else {
            maxTokens = validated;
        }
    }
    if (provider != nullptr && maxTokens.has_value() &&
        !provider->capabilities().supportsMaxTokens) {
        out.warnings.push_back(std::string("Provider '") + provider->id() +
            "' does not support maximum output tokens; it was not applied.");
        maxTokens = std::nullopt;
    }
    out.maxTokens = maxTokens;

    return out;
}

} // namespace answered
