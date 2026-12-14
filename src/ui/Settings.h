#pragma once

#include <string>

#include "Logger.h"
#include "core/ConfigManager.h"

namespace answered {

namespace ai {
class ProviderRegistry;
}

class Settings
{
public:
    Settings() = default;
    virtual ~Settings() = default;

    void render(ConfigManager& config);

    // Optional: when set, the AI defaults section lists the registered
    // providers and their known models instead of free-text fields.
    void setProviderRegistry(const ai::ProviderRegistry* registry)
    {
        m_providerRegistry = registry;
    }

private:
    // Phase 9F-D personalization editor drafts (UTF-8; converted to the
    // stored wide strings only when saved).
    struct PersonalizationDrafts {
        std::string resume;
        std::string skills;
        std::string projectBackground;
        std::string customInstructions;
        int maxChars{8000};
        bool enabled{true};

        bool operator==(const PersonalizationDrafts& other) const
        {
            return resume == other.resume && skills == other.skills &&
                projectBackground == other.projectBackground &&
                customInstructions == other.customInstructions &&
                maxChars == other.maxChars && enabled == other.enabled;
        }
        bool operator!=(const PersonalizationDrafts& other) const
        {
            return !(*this == other);
        }
    };

    void renderPersonalization(ConfigManager& config);
    PersonalizationDrafts storedPersonalization(const ConfigManager& config) const;
    void loadPersonalizationDrafts(const ConfigManager& config);

    // Phase 9E: global shortcut editor.
    void renderHotkeys();

    // Phase 9F-C global AI defaults editor.
    struct AiDefaultsDrafts {
        std::string providerId;
        std::string modelId;
        double temperature{0.5};
        bool temperatureEnabled{false};
        int maxTokens{0};

        bool operator==(const AiDefaultsDrafts& other) const
        {
            return providerId == other.providerId && modelId == other.modelId &&
                temperature == other.temperature &&
                temperatureEnabled == other.temperatureEnabled &&
                maxTokens == other.maxTokens;
        }
        bool operator!=(const AiDefaultsDrafts& other) const
        {
            return !(*this == other);
        }
    };
    void renderAiDefaults(ConfigManager& config);
    AiDefaultsDrafts storedAiDefaults(const ConfigManager& config) const;
    void loadAiDefaultsDrafts(const ConfigManager& config);

    const ai::ProviderRegistry* m_providerRegistry{nullptr};
    AiDefaultsDrafts m_aiDefaults;
    AiDefaultsDrafts m_aiDefaultsSnapshot;
    bool m_aiDefaultsLoaded{false};
    std::string m_aiDefaultsError;

    PersonalizationDrafts m_personalization;
    PersonalizationDrafts m_personalizationSnapshot;
    bool m_personalizationLoaded{false};
    std::string m_personalizationError;
    bool m_openClearPersonalization{false};
    bool m_openResetPersonalization{false};

    bool m_enableLogging{false};
    bool m_closeToTray{false};
    bool m_alwaysOnTop{false};
    bool m_hideFromTaskbar{false};
    bool m_excludeFromScreenCapture{false};
    // Hotkey editor error message (duplicate / registration failure).
    std::string m_hotkeyError;
    // API key input buffer for provider configuration.
    std::string m_keyInputBuffer;
};

} // namespace answered
