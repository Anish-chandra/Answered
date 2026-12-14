#include "pch.h"
#include "ConfigManager.h"

#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <filesystem>

namespace answered {

bool ConfigManager::initialize()
{
    // Get local app data path
    wchar_t appDataPath[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appDataPath))) {
        m_appDataPath = appDataPath;
    } else {
        // Fallback to USERPROFILE
        wchar_t userProfile[MAX_PATH];
        DWORD userProfileLen = GetEnvironmentVariableW(L"USERPROFILE", userProfile, MAX_PATH);
        if (userProfileLen > 0) {
            m_appDataPath = std::wstring(userProfile) + L"\\AppData\\Roaming";
        } else {
            m_appDataPath = L"C:\\Users\\Default\\AppData\\Roaming";
        }
    }

    const bool ok = initializeAt(m_appDataPath + L"\\Answered");
    Logger::get().info("ConfigManager initialized, app data: " + answered::to_utf8(m_appDataPath));
    return ok;
}

bool ConfigManager::initializeAt(const std::wstring& dataDir)
{
    m_appDataDir = dataDir;
    CreateDirectoryW(m_appDataDir.c_str(), nullptr);

    m_settingsPath = m_appDataDir + L"\\settings.json";
    loadSettings();
    return true;
}

void ConfigManager::shutdown()
{
    saveSettings();
}

std::wstring ConfigManager::getAppDataPath() const
{
    return m_appDataPath;
}

std::wstring ConfigManager::getAppDir() const
{
    return m_appDataDir;
}

std::wstring ConfigManager::getSettingsPath() const
{
    return m_settingsPath;
}

SettingsData ConfigManager::getSettings() const
{
    return m_settings;
}

void ConfigManager::setSettings(const SettingsData& settings)
{
    (void)trySetSettings(settings);
}

bool ConfigManager::trySetSettings(const SettingsData& settings)
{
    m_settings = settings;
    return saveSettingsInternal();
}

bool ConfigManager::hasSetting(const std::wstring& key) const
{
    if (key == L"theme") return !m_settings.m_theme.empty();
    if (key == L"dpi_awareness") return true;
    if (key == L"ui_scale") return true;
    if (key == L"last_check") return !m_settings.m_lastCheck.empty();
    if (key == L"window_width") return true;
    if (key == L"window_height") return true;
    if (key == L"window_always_on_top") return true;
    if (key == L"window_start_minimized") return true;
    if (key == L"window_minimize_to_tray") return true;
    if (key == L"window_close_to_tray") return true;
    if (key == L"window_restore_previous_state") return true;
    if (key == L"hide_from_taskbar") return true;
    if (key == L"exclude_from_screen_capture") return true;
    if (key == L"assistant_always_on_top") return true;
    if (key == L"assistant_opacity") return true;
    if (key == L"assistant_x") return true;
    if (key == L"assistant_y") return true;
    if (key == L"assistant_width") return true;
    if (key == L"assistant_height") return true;
    if (key == L"ai_provider") return true;
    if (key == L"ai_model") return true;
    if (key == L"ollama_base_url") return !m_settings.m_ollamaBaseUrl.empty();
    if (key == L"ai_active_profile") return !m_settings.m_aiActiveProfile.empty();
    if (m_customSettings.find(key) != m_customSettings.end()) return true;
    return false;
}

std::wstring ConfigManager::getSetting(const std::wstring& key, const std::wstring& defaultValue) const
{
    if (key == L"theme") {
        return m_settings.m_theme;
    } else if (key == L"dpi_awareness") {
        if (m_settings.m_dpiAwareness == DPIAwareness::PerMonitorDPIAware) return L"per-monitor";
        if (m_settings.m_dpiAwareness == DPIAwareness::SystemAware) return L"system";
    } else if (key == L"ui_scale") {
        return std::to_wstring(m_settings.m_uiScale);
    } else if (key == L"last_check") {
        return m_settings.m_lastCheck;
    } else if (key == L"window_width") {
        return std::to_wstring(m_settings.m_windowWidth);
    } else if (key == L"window_height") {
        return std::to_wstring(m_settings.m_windowHeight);
    } else if (key == L"window_always_on_top") {
        return m_settings.m_alwaysOnTop ? L"true" : L"false";
    } else if (key == L"window_start_minimized") {
        return m_settings.m_startMinimized ? L"true" : L"false";
    } else if (key == L"window_minimize_to_tray") {
        return m_settings.m_minimizeToTray ? L"true" : L"false";
    } else if (key == L"window_close_to_tray") {
        return m_settings.m_closeToTray ? L"true" : L"false";
    } else if (key == L"window_restore_previous_state") {
        return m_settings.m_restorePreviousState ? L"true" : L"false";
    } else if (key == L"hide_from_taskbar") {
        return m_settings.m_hideFromTaskbar ? L"true" : L"false";
    } else if (key == L"exclude_from_screen_capture") {
        return m_settings.m_excludeFromScreenCapture ? L"true" : L"false";
    } else if (key == L"assistant_always_on_top") {
        return m_settings.m_assistantAlwaysOnTop ? L"true" : L"false";
    } else if (key == L"assistant_opacity") {
        return std::to_wstring(m_settings.m_assistantOpacity);
    } else if (key == L"assistant_x") {
        return std::to_wstring(m_settings.m_assistantX);
    } else if (key == L"assistant_y") {
        return std::to_wstring(m_settings.m_assistantY);
    } else if (key == L"assistant_width") {
        return std::to_wstring(m_settings.m_assistantWidth);
    } else if (key == L"assistant_height") {
        return std::to_wstring(m_settings.m_assistantHeight);
    } else if (key == L"ai_provider") {
        return m_settings.m_aiProvider;
    } else if (key == L"ai_model") {
        return m_settings.m_aiModel;
    } else if (key == L"ollama_base_url") {
        return m_settings.m_ollamaBaseUrl;
    } else if (key == L"ai_active_profile") {
        return m_settings.m_aiActiveProfile;
    }
    // Generic feature settings persisted under custom_settings.
    const auto custom = m_customSettings.find(key);
    if (custom != m_customSettings.end()) {
        return custom->second;
    }
    return defaultValue;
}

void ConfigManager::setSetting(const std::wstring& key, const std::wstring& value)
{
    // Phase 9F-B: malformed numeric strings keep the previous value instead
    // of throwing out of the UI thread.
    auto toFloat = [](const std::wstring& v, float fallback) {
        try { return std::stof(answered::to_utf8(v)); } catch (...) { return fallback; }
    };
    auto toInt = [](const std::wstring& v, int fallback) {
        try { return std::stoi(answered::to_utf8(v)); } catch (...) { return fallback; }
    };
    if (key == L"theme") {
        m_settings.m_theme = value;
    } else if (key == L"dpi_awareness") {
        if (value == L"per-monitor") {
            m_settings.m_dpiAwareness = DPIAwareness::PerMonitorDPIAware;
        } else if (value == L"system") {
            m_settings.m_dpiAwareness = DPIAwareness::SystemAware;
        }
    } else if (key == L"ui_scale") {
        m_settings.m_uiScale = toFloat(value, m_settings.m_uiScale);
    } else if (key == L"last_check") {
        m_settings.m_lastCheck = value;
    } else if (key == L"window_width") {
        m_settings.m_windowWidth = toInt(value, m_settings.m_windowWidth);
    } else if (key == L"window_height") {
        m_settings.m_windowHeight = toInt(value, m_settings.m_windowHeight);
    } else if (key == L"window_always_on_top") {
        m_settings.m_alwaysOnTop = (value == L"true");
    } else if (key == L"window_start_minimized") {
        m_settings.m_startMinimized = (value == L"true");
    } else if (key == L"window_minimize_to_tray") {
        m_settings.m_minimizeToTray = (value == L"true");
    } else if (key == L"window_close_to_tray") {
        m_settings.m_closeToTray = (value == L"true");
    } else if (key == L"window_restore_previous_state") {
        m_settings.m_restorePreviousState = (value == L"true");
    } else if (key == L"hide_from_taskbar") {
        m_settings.m_hideFromTaskbar = (value == L"true");
    } else if (key == L"exclude_from_screen_capture") {
        m_settings.m_excludeFromScreenCapture = (value == L"true");
    } else if (key == L"assistant_always_on_top") {
        m_settings.m_assistantAlwaysOnTop = (value == L"true");
    } else if (key == L"assistant_opacity") {
        const float opacity = toFloat(value, m_settings.m_assistantOpacity);
        m_settings.m_assistantOpacity = std::clamp(opacity, 0.3f, 1.0f);
    } else if (key == L"assistant_x") {
        m_settings.m_assistantX = toInt(value, m_settings.m_assistantX);
    } else if (key == L"assistant_y") {
        m_settings.m_assistantY = toInt(value, m_settings.m_assistantY);
    } else if (key == L"assistant_width") {
        m_settings.m_assistantWidth = toInt(value, m_settings.m_assistantWidth);
    } else if (key == L"assistant_height") {
        m_settings.m_assistantHeight = toInt(value, m_settings.m_assistantHeight);
    } else if (key == L"ai_provider") {
        m_settings.m_aiProvider = value;
    } else if (key == L"ai_model") {
        m_settings.m_aiModel = value;
    } else if (key == L"ollama_base_url") {
        m_settings.m_ollamaBaseUrl = value;
    } else if (key == L"ai_active_profile") {
        m_settings.m_aiActiveProfile = value;
    } else if (!key.empty()) {
        // Unknown feature key: persist it in the custom_settings object.
        m_customSettings[key] = value;
    }
    saveSettingsInternal();
}

void ConfigManager::setAssistantGeometry(int x, int y, int width, int height)
{
    if (m_settings.m_assistantX == x && m_settings.m_assistantY == y &&
        m_settings.m_assistantWidth == width && m_settings.m_assistantHeight == height) {
        return;
    }
    m_settings.m_assistantX = x;
    m_settings.m_assistantY = y;
    m_settings.m_assistantWidth = width;
    m_settings.m_assistantHeight = height;
    saveSettingsInternal();
}

bool ConfigManager::getMinimizeToTray() const
{
    return m_settings.m_minimizeToTray;
}

bool ConfigManager::getPersonalizationEnabled() const
{
    return m_settings.m_personalizationEnabled;
}

void ConfigManager::setPersonalizationEnabled(bool value)
{
    m_settings.m_personalizationEnabled = value;
    saveSettingsInternal();
}

std::wstring ConfigManager::getPersonalizationResume() const
{
    return m_settings.m_personalizationResume;
}

void ConfigManager::setPersonalizationResume(const std::wstring& value)
{
    m_settings.m_personalizationResume = value;
    // Enforce max character limit.
    if (m_settings.m_personalizationMaxChars > 0 &&
        m_settings.m_personalizationResume.size() > m_settings.m_personalizationMaxChars) {
        m_settings.m_personalizationResume.resize(m_settings.m_personalizationMaxChars);
    }
    saveSettingsInternal();
}

std::wstring ConfigManager::getPersonalizationSkills() const
{
    return m_settings.m_personalizationSkills;
}

void ConfigManager::setPersonalizationSkills(const std::wstring& value)
{
    m_settings.m_personalizationSkills = value;
    // Enforce max character limit.
    if (m_settings.m_personalizationMaxChars > 0 &&
        m_settings.m_personalizationSkills.size() > m_settings.m_personalizationMaxChars) {
        m_settings.m_personalizationSkills.resize(m_settings.m_personalizationMaxChars);
    }
    saveSettingsInternal();
}

std::wstring ConfigManager::getPersonalizationProjectBackground() const
{
    return m_settings.m_personalizationProjectBackground;
}

void ConfigManager::setPersonalizationProjectBackground(const std::wstring& value)
{
    m_settings.m_personalizationProjectBackground = value;
    // Enforce max character limit.
    if (m_settings.m_personalizationMaxChars > 0 &&
        m_settings.m_personalizationProjectBackground.size() > m_settings.m_personalizationMaxChars) {
        m_settings.m_personalizationProjectBackground.resize(m_settings.m_personalizationMaxChars);
    }
    saveSettingsInternal();
}

std::wstring ConfigManager::getPersonalizationCustomInstructions() const
{
    return m_settings.m_personalizationCustomInstructions;
}

void ConfigManager::setPersonalizationCustomInstructions(const std::wstring& value)
{
    m_settings.m_personalizationCustomInstructions = value;
    // Enforce max character limit.
    if (m_settings.m_personalizationMaxChars > 0 &&
        m_settings.m_personalizationCustomInstructions.size() > m_settings.m_personalizationMaxChars) {
        m_settings.m_personalizationCustomInstructions.resize(m_settings.m_personalizationMaxChars);
    }
    saveSettingsInternal();
}

size_t ConfigManager::getPersonalizationMaxChars() const
{
    return m_settings.m_personalizationMaxChars;
}

std::wstring ConfigManager::personalizationContextText() const
{
    // Disabled personalization contributes nothing to the AI context; the
    // stored values stay untouched so re-enabling restores them.
    if (!m_settings.m_personalizationEnabled) {
        return L"";
    }

    std::wstring text;
    auto append = [&text](const wchar_t* label, const std::wstring& value) {
        if (value.empty()) {
            return;
        }
        if (!text.empty()) {
            text += L"\n\n";
        }
        text += label;
        text += L"\n";
        text += value;
    };
    append(L"Background / resume:", m_settings.m_personalizationResume);
    append(L"Skills:", m_settings.m_personalizationSkills);
    append(L"Project background:", m_settings.m_personalizationProjectBackground);
    append(L"Custom instructions:", m_settings.m_personalizationCustomInstructions);
    return text;
}

void ConfigManager::setPersonalizationMaxChars(size_t value)
{
    if (value > 0) {
        m_settings.m_personalizationMaxChars = value;
    }
    // Clamp to reasonable range.
    if (m_settings.m_personalizationMaxChars < 100) {
        m_settings.m_personalizationMaxChars = 8000;
    }
    saveSettingsInternal();
}

void ConfigManager::setMinimizeToTray(bool value)
{
    m_settings.m_minimizeToTray = value;
    saveSettingsInternal();
}

bool ConfigManager::getCloseToTray() const
{
    return m_settings.m_closeToTray;
}

void ConfigManager::setCloseToTray(bool value)
{
    m_settings.m_closeToTray = value;
    saveSettingsInternal();
}

// Default settings creation
SettingsData ConfigManager::createDefaultSettings()
{
    SettingsData defaults;
    defaults.m_uiScale = 1.0f;
    defaults.m_theme = L"dark";
    defaults.m_dpiAwareness = DPIAwareness::PerMonitorDPIAware;
    defaults.m_lastCheck = getCurrentTimeString();
    defaults.m_hideFromTaskbar = false;
    defaults.m_excludeFromScreenCapture = false;
    defaults.m_personalizationEnabled = true;
    defaults.m_personalizationResume = L"";
    defaults.m_personalizationSkills = L"";
    defaults.m_personalizationProjectBackground = L"";
    defaults.m_personalizationCustomInstructions = L"";
    defaults.m_personalizationMaxChars = 8000;
    return defaults;
}

std::wstring ConfigManager::getCurrentTimeString()
{
    auto now = std::chrono::system_clock::now();
    auto time_t_now = std::chrono::system_clock::to_time_t(now);
    wchar_t buffer[32];
    swprintf_s(buffer, 32, L"%lld", static_cast<long long>(time_t_now));
    return std::wstring(buffer);
}

void ConfigManager::loadSettings()
{
    m_rawJson = nlohmann::json::object();
    m_loadedSchemaVersion = 0;
    m_schemaVersionToWrite = kCurrentSchemaVersion;
    m_repairedFields.clear();
    m_migrationNote.clear();
    m_primaryKnownGood = false;

    const std::filesystem::path primaryPath(m_settingsPath);
    if (!std::filesystem::exists(primaryPath)) {
        m_settings = createDefaultSettings();
        m_loadedSchemaVersion = kCurrentSchemaVersion;
        saveSettingsInternal();
        return;
    }

    if (!loadFromFile(m_settingsPath)) {
        // The primary file is unreadable or corrupt. Recover the last-good
        // backup when it is valid, otherwise fall back to defaults. The
        // corrupt primary is never promoted to the backup.
        Logger::get().error("Settings file could not be parsed; trying the last-good backup");
        if (recoverFromBackup()) {
            m_migrationNote = "Recovered settings from the last-good backup.";
            Logger::get().info("Settings recovered from backup: " +
                               answered::to_utf8(m_settingsPath + L".bak"));
            validateSettings();
            saveSettingsInternal();
            return;
        }
        Logger::get().error("No valid settings backup; using defaults");
        m_settings = createDefaultSettings();
        m_loadedSchemaVersion = kCurrentSchemaVersion;
        m_migrationNote = "Settings were corrupt and no valid backup existed; defaults restored.";
        saveSettingsInternal();
        return;
    }

    considerMigration:
    if (m_loadedSchemaVersion > kCurrentSchemaVersion) {
        // A newer Answered wrote this file. Preserve the original untouched
        // copy before doing anything else, keep writing the original version
        // back, and continue with the values we understand.
        const std::wstring futureBackup = m_settingsPath + L".v" +
            std::to_wstring(m_loadedSchemaVersion) + L".backup";
        if (!std::filesystem::exists(std::filesystem::path(futureBackup))) {
            CopyFileW(m_settingsPath.c_str(), futureBackup.c_str(), FALSE);
        }
        m_schemaVersionToWrite = m_loadedSchemaVersion;
        m_migrationNote = "Settings file uses a newer schema version (" +
            std::to_string(m_loadedSchemaVersion) +
            "); the original was preserved as a backup and loaded best-effort.";
        Logger::get().warn("Settings schema version " +
            std::to_string(m_loadedSchemaVersion) + " is newer than supported " +
            std::to_string(kCurrentSchemaVersion) + "; original preserved");
    } else if (m_loadedSchemaVersion < kCurrentSchemaVersion) {
        // Older or unversioned file: all known keys were read with defaults
        // for missing ones. Write the upgraded file once; the operation is
        // idempotent because the next load sees the current version.
        m_migrationNote = "Settings migrated from schema version " +
            std::to_string(m_loadedSchemaVersion) + " to " +
            std::to_string(kCurrentSchemaVersion) + ".";
        Logger::get().info("Migrating settings from version " +
            std::to_string(m_loadedSchemaVersion) + " to " +
            std::to_string(kCurrentSchemaVersion));
    }

    validateSettings();

    if (m_loadedSchemaVersion < kCurrentSchemaVersion) {
        saveSettingsInternal();
    }
}

bool ConfigManager::loadFromFile(const std::wstring& path)
{
    try {
        const std::string narrowPath = answered::to_utf8(path);
        std::ifstream file(narrowPath);
        if (!file.is_open()) {
            return false;
        }
        nlohmann::json json;
        file >> json;
        if (!json.is_object()) {
            return false;
        }
        m_rawJson = json;
        m_loadedSchemaVersion = json.contains("schema_version") &&
                json["schema_version"].is_number_integer()
            ? json["schema_version"].get<int>()
            : 0;
        // Start from defaults so missing keys keep safe values, then overlay
        // every field present in the file.
        m_settings = createDefaultSettings();
        convertFromJson(json);
        m_primaryKnownGood = (path == m_settingsPath);
        return true;
    } catch (const std::exception& e) {
        Logger::get().error("Failed to parse settings JSON: " + std::string(e.what()));
        return false;
    }
}

bool ConfigManager::recoverFromBackup()
{
    const std::wstring backup = backupPath();
    if (!std::filesystem::exists(std::filesystem::path(backup))) {
        return false;
    }
    if (!loadFromFile(backup)) {
        return false;
    }
    // Everything came from a valid file; the primary is being rewritten.
    m_loadedSchemaVersion = m_loadedSchemaVersion > kCurrentSchemaVersion
        ? m_loadedSchemaVersion
        : kCurrentSchemaVersion;
    return true;
}

void ConfigManager::validateSettings()
{
    m_repairedFields.clear();

    auto repair = [this](const char* field) {
        m_repairedFields.push_back(field);
        Logger::get().warn(std::string("Settings field repaired: ") + field);
    };

    // UI scale: finite, clamped to [0.5, 2.0].
    if (!(m_settings.m_uiScale >= 0.5f && m_settings.m_uiScale <= 2.0f)) {
        m_settings.m_uiScale = std::clamp(m_settings.m_uiScale, 0.5f, 2.0f);
        if (!(m_settings.m_uiScale == m_settings.m_uiScale)) { // NaN
            m_settings.m_uiScale = 1.0f;
        }
        repair("ui_scale");
    }

    // Theme: only the two supported values.
    if (m_settings.m_theme != L"dark" && m_settings.m_theme != L"light") {
        m_settings.m_theme = L"dark";
        repair("theme");
    }

    // DPI awareness: enum range.
    const int dpiValue = static_cast<int>(m_settings.m_dpiAwareness);
    if (dpiValue < 0 || dpiValue > static_cast<int>(DPIAwareness::PerMonitorDPIAware)) {
        m_settings.m_dpiAwareness = DPIAwareness::PerMonitorDPIAware;
        repair("dpi_awareness");
    }

    // Window geometry: positive and bounded.
    if (m_settings.m_windowWidth < 320 || m_settings.m_windowWidth > 10000) {
        m_settings.m_windowWidth = std::clamp(m_settings.m_windowWidth, 320, 10000);
        repair("window_width");
    }
    if (m_settings.m_windowHeight < 240 || m_settings.m_windowHeight > 10000) {
        m_settings.m_windowHeight = std::clamp(m_settings.m_windowHeight, 240, 10000);
        repair("window_height");
    }

    // Assistant geometry: -1 is the documented "not positioned yet" sentinel.
    if (m_settings.m_assistantX != -1 &&
        (m_settings.m_assistantX < -32768 || m_settings.m_assistantX > 32768)) {
        m_settings.m_assistantX = -1;
        repair("assistant_x");
    }
    if (m_settings.m_assistantY != -1 &&
        (m_settings.m_assistantY < -32768 || m_settings.m_assistantY > 32768)) {
        m_settings.m_assistantY = -1;
        repair("assistant_y");
    }
    if (m_settings.m_assistantWidth < 320 || m_settings.m_assistantWidth > 10000) {
        m_settings.m_assistantWidth = std::clamp(m_settings.m_assistantWidth, 320, 10000);
        repair("assistant_width");
    }
    if (m_settings.m_assistantHeight < 300 || m_settings.m_assistantHeight > 10000) {
        m_settings.m_assistantHeight = std::clamp(m_settings.m_assistantHeight, 300, 10000);
        repair("assistant_height");
    }

    // Assistant opacity.
    if (!(m_settings.m_assistantOpacity >= 0.3f && m_settings.m_assistantOpacity <= 1.0f)) {
        m_settings.m_assistantOpacity = std::clamp(m_settings.m_assistantOpacity, 0.3f, 1.0f);
        if (!(m_settings.m_assistantOpacity == m_settings.m_assistantOpacity)) {
            m_settings.m_assistantOpacity = 1.0f;
        }
        repair("assistant_opacity");
    }

    // Personalization limits: bounded so a malformed file cannot request
    // unbounded memory. Field content is never truncated at load.
    if (m_settings.m_personalizationMaxChars < 100 ||
        m_settings.m_personalizationMaxChars > 1000000) {
        m_settings.m_personalizationMaxChars = 8000;
        repair("personalization_max_chars");
    }

    // Provider/model ids: length-bounded (they become file names / lookups).
    if (m_settings.m_aiProvider.size() > 64) {
        m_settings.m_aiProvider.resize(64);
        repair("ai_provider");
    }
    if (m_settings.m_aiModel.size() > 128) {
        m_settings.m_aiModel.resize(128);
        repair("ai_model");
    }

    // Phase 9F-C AI generation defaults.
    if (!std::isfinite(m_settings.m_aiTemperature) ||
        m_settings.m_aiTemperature < 0.0 || m_settings.m_aiTemperature > 2.0) {
        m_settings.m_aiTemperature = 0.5;
        repair("ai_temperature");
    }
    if (m_settings.m_aiMaxTokens < 0 || m_settings.m_aiMaxTokens > 1000000) {
        m_settings.m_aiMaxTokens = std::clamp(m_settings.m_aiMaxTokens, 0, 1000000);
        repair("ai_max_tokens");
    }
}

void ConfigManager::saveSettings()
{
    saveSettingsInternal();
}

bool ConfigManager::saveSettingsInternal()
{
    nlohmann::json json;
    convertToJson(json);

    const std::wstring tempPath = m_settingsPath + L".tmp";
    const std::string narrowTempPath = answered::to_utf8(tempPath);
    const std::string serialized = json.dump(4);

    // 1. Write the complete document to a temporary file in the same
    //    directory, then flush and close it.
    {
        std::ofstream tempFile(narrowTempPath, std::ios::binary | std::ios::trunc);
        if (!tempFile.is_open()) {
            Logger::get().error("Failed to write settings temp file");
            return false;
        }
        tempFile.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
        tempFile.flush();
        const bool writeOk = tempFile.good();
        tempFile.close();
        if (!writeOk || tempFile.fail()) {
            Logger::get().error("Failed to write the complete settings temp file");
            DeleteFileW(tempPath.c_str());
            return false;
        }
    }

    // 2. Refresh the last-good backup from the current primary, but only when
    //    the primary is known to be valid JSON. Corrupt or partially written
    //    data can therefore never replace the last-good backup.
    if (m_primaryKnownGood &&
        std::filesystem::exists(std::filesystem::path(m_settingsPath))) {
        if (!CopyFileW(m_settingsPath.c_str(), backupPath().c_str(), FALSE)) {
            Logger::get().warn("Could not refresh the settings backup; continuing");
        }
    }

    // 3. Atomically replace the primary with the fully written temp file.
    if (!MoveFileExW(tempPath.c_str(), m_settingsPath.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        Logger::get().error("Failed to replace the settings file, error=" +
                            std::to_string(GetLastError()));
        DeleteFileW(tempPath.c_str());
        return false;
    }
    m_primaryKnownGood = true;
    // Phase 9F-F: the written document becomes the merge base for the next
    // save, so unknown keys can never be lost to a stale snapshot.
    m_rawJson = std::move(json);
    return true;
}

nlohmann::json ConfigManager::getSettingsJson() const
{
    nlohmann::json json;
    convertToJson(json);
    return json;
}

nlohmann::json ConfigManager::getAiProfilesJson() const
{
    return m_settings.m_aiProfiles;
}

std::wstring ConfigManager::getActiveAiProfileId() const
{
    return m_settings.m_aiActiveProfile;
}

bool ConfigManager::setAiProfileData(const nlohmann::json& profiles,
                                     const std::wstring& activeProfileId)
{
    m_settings.m_aiProfiles = profiles.is_array() ? profiles : nlohmann::json::array();
    m_settings.m_aiActiveProfile = activeProfileId;
    return saveSettingsInternal();
}

nlohmann::json ConfigManager::getConversationsJson() const
{
    return m_conversations;
}

std::wstring ConfigManager::getActiveConversationId() const
{
    return m_activeConversationId;
}

bool ConfigManager::setConversationData(const nlohmann::json& conversations,
                                        const std::wstring& activeConversationId)
{
    m_conversations = conversations.is_array() ? conversations : nlohmann::json::array();
    m_activeConversationId = activeConversationId;
    return saveSettingsInternal();
}

void ConfigManager::convertFromJson(const nlohmann::json& json)
{
    // UI settings. Every read is type-checked so one malformed field can
    // never reset the rest of the file (Phase 9F-B).
    if (json.contains("ui_scale") && json["ui_scale"].is_number()) {
        m_settings.m_uiScale = json["ui_scale"].get<float>();
    }
    if (json.contains("theme") && json["theme"].is_string()) {
        m_settings.m_theme = answered::from_utf8(json["theme"].get<std::string>());
    }
    if (json.contains("dpi_awareness") && json["dpi_awareness"].is_number_integer()) {
        const int dpi = json["dpi_awareness"].get<int>();
        if (dpi >= 0 && dpi <= static_cast<int>(DPIAwareness::PerMonitorDPIAware)) {
            m_settings.m_dpiAwareness = static_cast<DPIAwareness>(dpi);
        }
    }

    // Phase 11D window behavior settings. Each is individually validated;
    // missing or malformed keys fall back to struct defaults below.
    if (json.contains("window_always_on_top") && json["window_always_on_top"].is_boolean()) {
        m_settings.m_alwaysOnTop = json["window_always_on_top"].get<bool>();
    }
    if (json.contains("window_start_minimized") && json["window_start_minimized"].is_boolean()) {
        m_settings.m_startMinimized = json["window_start_minimized"].get<bool>();
    }
    if (json.contains("window_minimize_to_tray") && json["window_minimize_to_tray"].is_boolean()) {
        m_settings.m_minimizeToTray = json["window_minimize_to_tray"].get<bool>();
    }
    if (json.contains("window_close_to_tray") && json["window_close_to_tray"].is_boolean()) {
        m_settings.m_closeToTray = json["window_close_to_tray"].get<bool>();
    }
    if (json.contains("window_restore_previous_state") && json["window_restore_previous_state"].is_boolean()) {
        m_settings.m_restorePreviousState = json["window_restore_previous_state"].get<bool>();
    }
    if (json.contains("hide_from_taskbar") && json["hide_from_taskbar"].is_boolean()) {
        m_settings.m_hideFromTaskbar = json["hide_from_taskbar"].get<bool>();
    }
    if (json.contains("exclude_from_screen_capture") && json["exclude_from_screen_capture"].is_boolean()) {
        m_settings.m_excludeFromScreenCapture = json["exclude_from_screen_capture"].get<bool>();
    }

    // Phase 4 Assistant window controls (independent from the Dashboard).
    if (json.contains("assistant_always_on_top") && json["assistant_always_on_top"].is_boolean()) {
        m_settings.m_assistantAlwaysOnTop = json["assistant_always_on_top"].get<bool>();
    }
    if (json.contains("assistant_opacity") && json["assistant_opacity"].is_number()) {
        m_settings.m_assistantOpacity = std::clamp(json["assistant_opacity"].get<float>(), 0.3f, 1.0f);
    }
    if (json.contains("assistant_x") && json["assistant_x"].is_number_integer()) {
        m_settings.m_assistantX = json["assistant_x"].get<int>();
    }
    if (json.contains("assistant_y") && json["assistant_y"].is_number_integer()) {
        m_settings.m_assistantY = json["assistant_y"].get<int>();
    }
    if (json.contains("assistant_width") && json["assistant_width"].is_number_integer()) {
        m_settings.m_assistantWidth = std::clamp(json["assistant_width"].get<int>(), 320, 10000);
    }
    if (json.contains("assistant_height") && json["assistant_height"].is_number_integer()) {
        m_settings.m_assistantHeight = std::clamp(json["assistant_height"].get<int>(), 300, 10000);
    }

    // AI provider selection (never credentials).
    if (json.contains("ai_provider") && json["ai_provider"].is_string()) {
        m_settings.m_aiProvider = answered::from_utf8(json["ai_provider"].get<std::string>());
    }
    if (json.contains("ai_model") && json["ai_model"].is_string()) {
        m_settings.m_aiModel = answered::from_utf8(json["ai_model"].get<std::string>());
    }
    // Phase 9F-C global generation defaults. Missing keys keep the defaults.
    if (json.contains("ai_temperature") && json["ai_temperature"].is_number()) {
        m_settings.m_aiTemperature = json["ai_temperature"].get<double>();
    }
    if (json.contains("ai_temperature_enabled") && json["ai_temperature_enabled"].is_boolean()) {
        m_settings.m_aiTemperatureEnabled = json["ai_temperature_enabled"].get<bool>();
    }
    if (json.contains("ai_max_tokens") && json["ai_max_tokens"].is_number_integer()) {
        m_settings.m_aiMaxTokens = json["ai_max_tokens"].get<int>();
    }
    if (json.contains("ollama_base_url") && json["ollama_base_url"].is_string()) {
        m_settings.m_ollamaBaseUrl = answered::from_utf8(json["ollama_base_url"].get<std::string>());
    }

    // Phase 7 profiles. Structural validation happens in AiProfileManager;
    // here only the container/field types are checked so a malformed file
    // cannot throw during load.
    if (json.contains("ai_profiles") && json["ai_profiles"].is_array()) {
        m_settings.m_aiProfiles = json["ai_profiles"];
    } else {
        m_settings.m_aiProfiles = nlohmann::json::array();
    }
    if (json.contains("ai_active_profile") && json["ai_active_profile"].is_string()) {
        m_settings.m_aiActiveProfile = answered::from_utf8(json["ai_active_profile"].get<std::string>());
    }

    // Phase 8D conversation history. Only the container/field types are
    // checked here; ConversationManager validates individual entries.
    if (json.contains("conversations") && json["conversations"].is_array()) {
        m_conversations = json["conversations"];
    } else {
        m_conversations = nlohmann::json::array();
    }
    if (json.contains("active_conversation_id") && json["active_conversation_id"].is_string()) {
        m_activeConversationId = answered::from_utf8(json["active_conversation_id"].get<std::string>());
    }

    // Phase 9D personalization. Missing fields receive safe defaults;
    // malformed fields do not crash startup.
    if (json.contains("personalization_enabled") && json["personalization_enabled"].is_boolean()) {
        m_settings.m_personalizationEnabled = json["personalization_enabled"].get<bool>();
    }
    if (json.contains("personalization_resume") && json["personalization_resume"].is_string()) {
        m_settings.m_personalizationResume = answered::from_utf8(json["personalization_resume"].get<std::string>());
    }
    if (json.contains("personalization_skills") && json["personalization_skills"].is_string()) {
        m_settings.m_personalizationSkills = answered::from_utf8(json["personalization_skills"].get<std::string>());
    }
    if (json.contains("personalization_project_background") && json["personalization_project_background"].is_string()) {
        m_settings.m_personalizationProjectBackground = answered::from_utf8(json["personalization_project_background"].get<std::string>());
    }
    if (json.contains("personalization_custom_instructions") && json["personalization_custom_instructions"].is_string()) {
        m_settings.m_personalizationCustomInstructions = answered::from_utf8(json["personalization_custom_instructions"].get<std::string>());
    }
    if (json.contains("personalization_max_chars") && json["personalization_max_chars"].is_number()) {
        m_settings.m_personalizationMaxChars = json["personalization_max_chars"].get<size_t>();
        if (m_settings.m_personalizationMaxChars < 100) {
            m_settings.m_personalizationMaxChars = 8000; // safe fallback
        }
    }

    // Window geometry (type-checked; bounds are enforced in validateSettings).
    if (json.contains("window_width") && json["window_width"].is_number_integer()) {
        m_settings.m_windowWidth = json["window_width"].get<int>();
    }
    if (json.contains("window_height") && json["window_height"].is_number_integer()) {
        m_settings.m_windowHeight = json["window_height"].get<int>();
    }

    // General settings
    if (json.contains("last_check") && json["last_check"].is_string()) {
        m_settings.m_lastCheck = answered::from_utf8(json["last_check"].get<std::string>());
    }

    // Generic feature settings (hotkeys, audio, interview). String-valued
    // entries only; anything else is ignored and preserved in the raw JSON.
    m_customSettings.clear();
    if (json.contains("custom_settings") && json["custom_settings"].is_object()) {
        for (auto it = json["custom_settings"].begin();
             it != json["custom_settings"].end(); ++it) {
            if (it.value().is_string()) {
                m_customSettings[answered::from_utf8(it.key())] =
                    answered::from_utf8(it.value().get<std::string>());
            }
        }
    }

    Logger::get().debug("Settings converted from JSON");
}

void ConfigManager::convertToJson(nlohmann::json& json) const
{
    // Phase 9F-B: start from the last loaded document so unknown or future
    // keys (and any configuration this version does not understand) are
    // preserved instead of being silently dropped.
    json = m_rawJson.is_object() ? m_rawJson : nlohmann::json::object();

    // Schema version. A file written by a newer version keeps its version
    // number so we never downgrade it (the original is also backed up).
    json["schema_version"] = m_schemaVersionToWrite;

    // UI settings
    json["ui_scale"] = m_settings.m_uiScale;
    json["theme"] = answered::to_utf8(m_settings.m_theme);
    json["dpi_awareness"] = static_cast<int>(m_settings.m_dpiAwareness);

    // Phase 11D window behavior settings. All are written so they survive
    // every save. Unknown keys and unknown hotkey actions continue to be
    // preserved via the m_rawJson merge pattern.
    json["window_always_on_top"] = m_settings.m_alwaysOnTop;
    json["window_start_minimized"] = m_settings.m_startMinimized;
    json["window_minimize_to_tray"] = m_settings.m_minimizeToTray;
    json["window_close_to_tray"] = m_settings.m_closeToTray;
    json["window_restore_previous_state"] = m_settings.m_restorePreviousState;
    json["hide_from_taskbar"] = m_settings.m_hideFromTaskbar;
    json["exclude_from_screen_capture"] = m_settings.m_excludeFromScreenCapture;

    // Phase 4 Assistant window controls.
    json["assistant_always_on_top"] = m_settings.m_assistantAlwaysOnTop;
    json["assistant_opacity"] = m_settings.m_assistantOpacity;
    json["assistant_x"] = m_settings.m_assistantX;
    json["assistant_y"] = m_settings.m_assistantY;
    json["assistant_width"] = m_settings.m_assistantWidth;
    json["assistant_height"] = m_settings.m_assistantHeight;

    // AI provider selection (never credentials).
    json["ai_provider"] = answered::to_utf8(m_settings.m_aiProvider);
    json["ai_model"] = answered::to_utf8(m_settings.m_aiModel);
    json["ai_temperature"] = m_settings.m_aiTemperature;
    json["ai_temperature_enabled"] = m_settings.m_aiTemperatureEnabled;
    json["ai_max_tokens"] = m_settings.m_aiMaxTokens;
    json["ollama_base_url"] = answered::to_utf8(m_settings.m_ollamaBaseUrl);

    // Phase 7 profiles (non-secret).
    json["ai_profiles"] = m_settings.m_aiProfiles.is_array()
        ? m_settings.m_aiProfiles
        : nlohmann::json::array();
    json["ai_active_profile"] = answered::to_utf8(m_settings.m_aiActiveProfile);

    // Phase 8D conversation history (non-secret).
    json["conversations"] = m_conversations.is_array() ? m_conversations : nlohmann::json::array();
    json["active_conversation_id"] = answered::to_utf8(m_activeConversationId);

    // Window geometry
    json["window_width"] = m_settings.m_windowWidth;
    json["window_height"] = m_settings.m_windowHeight;

    // General settings
    json["last_check"] = answered::to_utf8(m_settings.m_lastCheck);

    // Phase 9D personalization (non-secret; never contains API keys or
    // private file paths). Written so they survive every save and are
    // compatible with older settings files that lack these keys.
    json["personalization_enabled"] = m_settings.m_personalizationEnabled;
    json["personalization_resume"] = answered::to_utf8(m_settings.m_personalizationResume);
    json["personalization_skills"] = answered::to_utf8(m_settings.m_personalizationSkills);
    json["personalization_project_background"] = answered::to_utf8(m_settings.m_personalizationProjectBackground);
    json["personalization_custom_instructions"] = answered::to_utf8(m_settings.m_personalizationCustomInstructions);
    json["personalization_max_chars"] = static_cast<int>(m_settings.m_personalizationMaxChars);

    // Generic feature settings (hotkeys, audio, interview).
    nlohmann::json custom = nlohmann::json::object();
    for (const auto& entry : m_customSettings) {
        custom[answered::to_utf8(entry.first)] = answered::to_utf8(entry.second);
    }
    json["custom_settings"] = std::move(custom);

    Logger::get().debug("Settings converted to JSON");
}

} // namespace answered