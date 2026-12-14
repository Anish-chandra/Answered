#pragma once

#include <string>
#include <vector>
#include <map>
#include <windows.h>
#include <memory>

#include "Logger.h"
#include "nlohmann/json.hpp"
#include "Utf8.h"

namespace answered {

// DPI Awareness context - from Windows SDK
// PROCESS_PER_MONITOR_DPI_AWARE is defined in ShellScalingApi.h (Windows 8.1+)
enum class DPIAwareness {
    Unaware = 0,
    SystemAware = 1,
    PerMonitorAware = 2,
    PerMonitorDPIAware = 3
};

struct SettingsData {
    float m_uiScale{1.0f};
    std::wstring m_theme{L"dark"};
    DPIAwareness m_dpiAwareness{DPIAwareness::PerMonitorDPIAware};
    std::wstring m_lastCheck;
    int m_windowWidth{1280};
    int m_windowHeight{720};
    // Phase 11D window behavior options. All are additive; missing keys in
    // older configuration files fall back to these defaults.
    bool m_alwaysOnTop{false};
    bool m_startMinimized{false};
    bool m_minimizeToTray{false};
    bool m_closeToTray{false};
    bool m_restorePreviousState{true};
    bool m_hideFromTaskbar{false};
    bool m_excludeFromScreenCapture{false};
    // Phase 4 Assistant window controls. These are stored independently from
    // the Dashboard window settings above so the two windows never share
    // geometry or behavior.
    bool m_assistantAlwaysOnTop{false};
    float m_assistantOpacity{1.0f};
    int m_assistantX{-1};
    int m_assistantY{-1};
    int m_assistantWidth{520};
    int m_assistantHeight{460};
    // AI provider selection (non-secret). API keys live in the DPAPI store.
    std::wstring m_aiProvider{L"openai"};
    std::wstring m_aiModel{L"gpt-4o-mini"};
    // Phase 9F-C global generation defaults (non-secret). Per-conversation
    // overrides live on the conversation and take precedence.
    double m_aiTemperature{0.5};
    bool m_aiTemperatureEnabled{false};
    int m_aiMaxTokens{0}; // 0 = provider default
    // Local Ollama server (non-secret). No API key is involved.
    std::wstring m_ollamaBaseUrl{L"http://localhost:11434"};
    // Phase 7 AI profiles (non-secret). Profiles and the active selection are
    // stored in settings.json; API keys remain in the DPAPI credential store.
    nlohmann::json m_aiProfiles{nlohmann::json::array()};
    std::wstring m_aiActiveProfile{L"builtin-general"};
    // Phase 9D personalization (resume, skills, project background, custom
    // instructions). Stored in settings.json; never contains API keys or
    // private file paths. Missing fields receive safe defaults on load.
    // Enable/disable control per-profile.
    bool m_personalizationEnabled{true};
    std::wstring m_personalizationResume{L""};
    std::wstring m_personalizationSkills{L""};
    std::wstring m_personalizationProjectBackground{L""};
    std::wstring m_personalizationCustomInstructions{L""};
    // Size limits for personalization fields (prevent unbounded memory).
    // These are soft limits; the UI should respect them but the persistence
    // layer never silently truncates — it records a validation error and
    // stores what fits, or the trimmed content if the UI permits.
    size_t m_personalizationMaxChars{8000};
};

class ConfigManager
{
public:
    // Phase 9F-B settings schema version.
    // Version history:
    //   0/1 (unversioned legacy files) -> 2: explicit version key, unknown
    //       keys preserved on save, field-level validation.
    //   2 -> 3 (Phase 9F-C): global AI generation defaults
    //       (ai_temperature, ai_temperature_enabled, ai_max_tokens).
    //       Missing keys receive safe defaults.
    static constexpr int kCurrentSchemaVersion = 3;

    ConfigManager() = default;
    virtual ~ConfigManager() = default;

    static ConfigManager& get()
    {
        static ConfigManager instance;
        return instance;
    }

    bool initialize();

    // Initializes against an explicit data directory instead of the
    // per-user AppData location. Used by tests and by portable setups; the
    // directory is created when missing.
    bool initializeAt(const std::wstring& dataDir);

    void shutdown();

    std::wstring getAppDataPath() const;
    std::wstring getAppDir() const;
    std::wstring getSettingsPath() const;

    SettingsData getSettings() const;
    void setSettings(const SettingsData& settings);

    // Applies settings in memory and persists them. Returns false when the
    // file could not be written (the in-memory values are still updated), so
    // callers can report the failure instead of a false success.
    bool trySetSettings(const SettingsData& settings);

    bool hasSetting(const std::wstring& key) const;
    void setSetting(const std::wstring& key, const std::wstring& value);
    std::wstring getSetting(const std::wstring& key, const std::wstring& defaultValue = L"") const;

    nlohmann::json getSettingsJson() const;
    SettingsData createDefaultSettings();

    // Phase 7 AI profiles. The JSON value is the complete profile array; the
    // active id is stored separately. Both are written in one atomic settings
    // save. Profile data is never secret and never contains API keys.
    nlohmann::json getAiProfilesJson() const;
    std::wstring getActiveAiProfileId() const;
    bool setAiProfileData(const nlohmann::json& profiles,
                          const std::wstring& activeProfileId);

    // Phase 8D conversation history (non-secret). The JSON value is the
    // complete conversation array; the active conversation id is stored
    // separately. Both are written in one atomic settings save and never
    // contain API keys (those remain in the DPAPI credential store).
    nlohmann::json getConversationsJson() const;
    std::wstring getActiveConversationId() const;
    bool setConversationData(const nlohmann::json& conversations,
                             const std::wstring& activeConversationId);

    // Phase 11D window behavior options. Each setter persists immediately and
    // is a no-op when the value has not changed.
    bool getAlwaysOnTop() const;
    void setAlwaysOnTop(bool value);
    bool getStartMinimized() const;
    void setStartMinimized(bool value);
    bool getMinimizeToTray() const;
    void setMinimizeToTray(bool value);
    bool getCloseToTray() const;
    void setCloseToTray(bool value);
    bool getRestorePreviousState() const;
    void setRestorePreviousState(bool value);
    bool getHideFromTaskbar() const;
    void setHideFromTaskbar(bool value);
    bool getExcludeFromScreenCapture() const;
    void setExcludeFromScreenCapture(bool value);

    // Independent Assistant window geometry. The four values are written in
    // a single settings save.
    void setAssistantGeometry(int x, int y, int width, int height);

    // Phase 9D personalization accessors. Missing fields receive safe defaults.
    bool getPersonalizationEnabled() const;
    void setPersonalizationEnabled(bool value);
    std::wstring getPersonalizationResume() const;
    void setPersonalizationResume(const std::wstring& value);
    std::wstring getPersonalizationSkills() const;
    void setPersonalizationSkills(const std::wstring& value);
    std::wstring getPersonalizationProjectBackground() const;
    void setPersonalizationProjectBackground(const std::wstring& value);
    std::wstring getPersonalizationCustomInstructions() const;
    void setPersonalizationCustomInstructions(const std::wstring& value);
    size_t getPersonalizationMaxChars() const;
    void setPersonalizationMaxChars(size_t value);

    // Returns the labelled combination of all four personalization content
    // fields (resume, skills, project background, custom instructions) for
    // the AI context. Empty when personalization is disabled or all fields are
    // empty. Content is never truncated here and never logged.
    std::wstring personalizationContextText() const;

    // Phase 9F-B non-secret diagnostics for the last load.
    // loadedSchemaVersion: the schema_version found in the file (0 when the
    //   file was unversioned).
    // repairedFields: names of fields that were clamped or reset by
    //   validation (never their values).
    // lastMigrationNote: a short non-secret description of the last
    //   migration/recovery decision ("" when nothing happened).
    int loadedSchemaVersion() const { return m_loadedSchemaVersion; }
    const std::vector<std::string>& repairedFields() const { return m_repairedFields; }
    const std::string& lastMigrationNote() const { return m_migrationNote; }

private:
    SettingsData m_settings;
    std::wstring m_appDataPath;
    std::wstring m_appDataDir;
    std::wstring m_settingsPath;

    // Phase 8D conversation history. Kept outside SettingsData so the
    // frequently copied SettingsData stays small; persisted in settings.json.
    nlohmann::json m_conversations{nlohmann::json::array()};
    std::wstring m_activeConversationId;

    // Phase 9F-B: the complete last loaded JSON object. Known keys are
    // written over a copy of it on save, so unknown/unrelated keys survive
    // every save.
    nlohmann::json m_rawJson{nlohmann::json::object()};
    // Generic feature settings (hotkeys, audio, interview) stored under the
    // "custom_settings" object so they round-trip without schema changes.
    std::map<std::wstring, std::wstring> m_customSettings;
    int m_loadedSchemaVersion{0};
    int m_schemaVersionToWrite{kCurrentSchemaVersion};
    std::vector<std::string> m_repairedFields;
    std::string m_migrationNote;
    // True when the primary file is known to contain valid JSON (loaded
    // successfully or written by us). Only then may it become the backup.
    bool m_primaryKnownGood{false};

    void loadSettings();
    void saveSettings();
    bool saveSettingsInternal();
    void convertFromJson(const nlohmann::json& json);
    void convertToJson(nlohmann::json& json) const;
    std::wstring getCurrentTimeString();

    // Phase 9F-B helpers.
    bool loadFromFile(const std::wstring& path);
    bool recoverFromBackup();
    void validateSettings();
    std::wstring backupPath() const { return m_settingsPath + L".bak"; }
};

} // namespace answered