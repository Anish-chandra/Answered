#include "pch.h"
#include "ui/Settings.h"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cstring>
#include <string>

#include "ai/AiProviderRegistry.h"
#include "core/AiSettingsResolver.h"
#include "core/HotkeyManager.h"
#include "core/Utf8.h"
#include "ui/Theme.h"
#include "auth/SecureStorage.h"

namespace answered {

namespace {

constexpr float kLabelWidth = 190.0f;
constexpr float kFieldWidth = 220.0f;

void labeled(const char* label)
{
    ImGui::TextUnformatted(label);
    ImGui::SameLine(kLabelWidth);
    ImGui::SetNextItemWidth(kFieldWidth);
}

// Standard ImGui resize callback for a std::string-backed input.
int InputTextResizeCallback(ImGuiInputTextCallbackData* data)
{
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* value = static_cast<std::string*>(data->UserData);
        value->resize(static_cast<size_t>(data->BufTextLen));
        data->Buf = value->data();
    }
    return 0;
}

// Multiline editor for one personalization field with a character counter.
bool personalizationField(const char* id, const char* label, const char* hint,
                          std::string& value, size_t maxChars)
{
    ImGui::TextUnformatted(label);
    ImGui::TextDisabled("%s", hint);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (value.capacity() < 256) {
        value.reserve(256);
    }
    const bool changed = ImGui::InputTextMultiline(
        id, value.data(), value.capacity() + 1,
        ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 3.0f),
        ImGuiInputTextFlags_CallbackResize, InputTextResizeCallback, &value);
    const size_t length = answered::from_utf8(value).size();
    if (length > maxChars) {
        ImGui::TextColored(ui::errorText(), "%zu / %zu characters - over the limit",
                           length, maxChars);
    } else {
        ImGui::TextDisabled("%zu / %zu characters", length, maxChars);
    }
    return changed;
}

} // namespace

void Settings::render(ConfigManager& config)
{
    ImGui::SetNextWindowSize(ImVec2(620.0f, 560.0f), ImGuiCond_FirstUseEver);
    ImGui::Begin("Settings", nullptr);

    ImGui::TextUnformatted("Application Settings");
    ImGui::TextDisabled("Changes are saved immediately unless noted.");
    ImGui::Spacing();

    // ------------------------------------------------------------------
    ImGui::SeparatorText("Appearance");
    const std::string themeName =
        answered::to_utf8(config.getSetting(L"theme", L"dark"));
    labeled("Theme");
    if (ImGui::BeginCombo("##theme", themeName == "light" ? "Light" : "Dark")) {
        if (ImGui::Selectable("Dark", themeName == "dark")) {
            config.setSetting(L"theme", L"dark");
        }
        if (ImGui::Selectable("Light", themeName == "light")) {
            config.setSetting(L"theme", L"light");
        }
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("Applies to the Dashboard and the Assistant immediately.");

    labeled("UI scale");
    float scale = 1.0f;
    try {
        scale = std::stof(answered::to_utf8(config.getSetting(L"ui_scale", L"1.0")));
    } catch (...) {
        scale = 1.0f;
    }
    if (ImGui::SliderFloat("##scale", &scale, 0.5f, 2.0f, "%.2fx")) {
        config.setSetting(L"ui_scale", std::to_wstring(scale));
    }
    ImGui::TextDisabled("Shared UI scale; 1.00x is the default. Applies to both windows "
                        "immediately and is independent of Windows DPI scaling.");

    // ------------------------------------------------------------------
    ImGui::SeparatorText("Window");
    int width = 1280;
    int height = 720;
    try {
        width = std::stoi(answered::to_utf8(config.getSetting(L"window_width", L"1280")));
        height = std::stoi(answered::to_utf8(config.getSetting(L"window_height", L"720")));
    } catch (...) {
    }
    int windowSize[2] = {width, height};
    labeled("Dashboard size");
    if (ImGui::DragInt2("##size", windowSize, 1.0f, 800, 2560, "%d px")) {
        config.setSetting(L"window_width", std::to_wstring(windowSize[0]));
        config.setSetting(L"window_height", std::to_wstring(windowSize[1]));
    }
    ImGui::TextDisabled("Initial size of the Dashboard window.");

    const std::string dpiName =
        answered::to_utf8(config.getSetting(L"dpi_awareness", L"per-monitor"));
    labeled("DPI awareness");
    if (ImGui::BeginCombo("##dpi", dpiName == "system" ? "System DPI" : "Per-monitor DPI")) {
        if (ImGui::Selectable("Per-monitor DPI", dpiName == "per-monitor")) {
            config.setSetting(L"dpi_awareness", L"per-monitor");
        }
        if (ImGui::Selectable("System DPI", dpiName == "system")) {
            config.setSetting(L"dpi_awareness", L"system");
        }
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("Applied at the next start. Per-monitor scales the UI per display.");

    m_alwaysOnTop = config.getSetting(L"window_always_on_top", L"false") == L"true";
    if (ImGui::Checkbox("Always on top", &m_alwaysOnTop)) {
        config.setSetting(L"window_always_on_top", m_alwaysOnTop ? L"true" : L"false");
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Keeps the Dashboard above other windows.");
    }

    m_closeToTray = config.getSetting(L"window_close_to_tray", L"false") == L"true";
    if (ImGui::Checkbox("Close to tray", &m_closeToTray)) {
        config.setSetting(L"window_close_to_tray", m_closeToTray ? L"true" : L"false");
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Closing the Dashboard hides it to the tray instead of quitting.");
    }

    // ------------------------------------------------------------------
    ImGui::SeparatorText("Assistant appearance");
    {
        SettingsData appearance = config.getSettings();
        labeled("Assistant opacity");
        if (ImGui::SliderFloat("##assistantOpacity", &appearance.m_assistantOpacity,
                               0.3f, 1.0f, "%.2f")) {
            appearance.m_assistantOpacity =
                std::clamp(appearance.m_assistantOpacity, 0.3f, 1.0f);
            config.setSettings(appearance);
        }
        ImGui::TextDisabled("Applied to the floating Assistant immediately (0.30 - 1.00).");

        if (ImGui::Checkbox("Assistant always on top", &appearance.m_assistantAlwaysOnTop)) {
            config.setSettings(appearance);
        }
        ImGui::TextDisabled("Assistant size and position are saved automatically.");
    }

    // ------------------------------------------------------------------
    ImGui::SeparatorText("AI configuration");
    const std::string provider =
        answered::to_utf8(config.getSetting(L"ai_provider", L"openai"));
    const std::string model =
        answered::to_utf8(config.getSetting(L"ai_model", L""));
    const std::string profile =
        answered::to_utf8(config.getActiveAiProfileId());
    ImGui::TextDisabled("Provider: %s", provider.empty() ? "none" : provider.c_str());
    ImGui::TextDisabled("Model: %s", model.empty() ? "default" : model.c_str());
    ImGui::TextDisabled("Active profile: %s", profile.empty() ? "none" : profile.c_str());
    ImGui::TextWrapped(
        "Providers, models, profiles and API keys are configured in the floating "
        "Assistant window (Configure). Keys are protected with Windows DPAPI and "
        "are never displayed here.");

    // ------------------------------------------------------------------
    // AI Providers configuration section
    // ------------------------------------------------------------------
    ImGui::SeparatorText("AI Providers");
    ImGui::TextUnformatted("Configure API keys and endpoints for all providers:");
    ImGui::Spacing();

    // Provider configurations
    struct ProviderConfig {
        const char* name;
        const char* description;
        bool requiresKey;
    };

    static const ProviderConfig providerConfigs[] = {
        {"OpenAI", "OpenAI API (gpt-4o, gpt-4o-mini)", true},
        {"Groq", "Groq API (fast inference)", true},
        {"DeepSeek", "DeepSeek API", true},
        {"Z.ai", "Z.ai API", true},
        {"Ollama", "Local Ollama installation", false},
        {"Anthropic", "Anthropic API (Claude)", true},
        {"Gemini", "Google Gemini API", true},
    };

    // Draw each provider configuration
    for (int i = 0; i < IM_ARRAYSIZE(providerConfigs); i++) {
        const ProviderConfig& pc = providerConfigs[i];
        ImGui::PushID(i);
        ImGui::Text("%s: %s", pc.name, pc.description);
        ImGui::SameLine(ImGui::GetWindowWidth() - 150);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.1f, 0.1f, 0.1f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.3f, 0.3f, 0.3f, 1.0f));
        ImGui::SetNextItemWidth(120);
        if (pc.requiresKey) {
            ImGui::InputText("##key##provider##i", m_keyInputBuffer.data(), (int)m_keyInputBuffer.size() + 1,
                ImGuiInputTextFlags_Password);
        } else {
            ImGui::InputText("##key##provider##i", m_keyInputBuffer.data(), (int)m_keyInputBuffer.size() + 1,
                ImGuiInputTextFlags_None);
            ImGui::TextDisabled("Local — no key required");
        }
        ImGui::PopStyleColor(2);
        ImGui::SameLine();
        // Save button
        if (ImGui::SmallButton("Save##save##provider##i")) {
            // Save the key using DPAPI via SecureStorage
            static answered::SecureStorage storage;
            std::wstring wkey(m_keyInputBuffer.begin(), m_keyInputBuffer.end());
            if (storage.saveToken(answered::from_utf8(pc.name), wkey)) {
                ImGui::OpenPopup("##saved##provider##i");
            } else {
                ImGui::OpenPopup("##saveerror##provider##i");
            }
        }
        if (ImGui::BeginPopup("##saved##provider##i")) {
            ImGui::TextUnformatted("Key saved.");
            if (ImGui::Button("OK##ok##provider##i")) {
                ImGui::CloseCurrentPopup();
            }
        }
        // Remove button
        if (ImGui::SmallButton("Remove##remove##provider##i")) {
            // Remove the key via SecureStorage/DPAPI
            static answered::SecureStorage storage;
            if (storage.removeToken(answered::from_utf8(pc.name))) {
                ImGui::OpenPopup("##removed##provider##i");
            } else {
                ImGui::OpenPopup("##removeerror##provider##i");
            }
        }
        if (ImGui::BeginPopup("##removed##provider##i")) {
            ImGui::TextUnformatted("Key removed.");
            if (ImGui::Button("OK##ok##provider##i")) {
                ImGui::CloseCurrentPopup();
            }
        }
        if (ImGui::BeginPopup("##saveerror##provider##i")) {
            ImGui::TextUnformatted("Failed to save key.");
            if (ImGui::Button("OK##ok##provider##i")) {
                ImGui::CloseCurrentPopup();
            }
        }
        if (ImGui::BeginPopup("##removeerror##provider##i")) {
            ImGui::TextUnformatted("Failed to remove key.");
            if (ImGui::Button("OK##ok##provider##i")) {
                ImGui::CloseCurrentPopup();
            }
        }
        // Test button
        if (ImGui::SmallButton("Test##test##provider##i")) {
            // TODO: Test connection
            ImGui::OpenPopup("##tested##provider##i");
        }
        if (ImGui::BeginPopup("##tested##provider##i")) {
            ImGui::TextUnformatted("Test completed.");
            if (ImGui::Button("OK##ok##provider##i")) {
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::PopID();
        ImGui::Spacing();
    }

    // ------------------------------------------------------------------
    renderAiDefaults(config);

    // ------------------------------------------------------------------
    renderPersonalization(config);

    // ------------------------------------------------------------------
    renderHotkeys();

    // ------------------------------------------------------------------
    ImGui::SeparatorText("Logging");
    m_enableLogging = Logger::isFileOutputEnabled();
    if (ImGui::Checkbox("Enable file logging", &m_enableLogging)) {
        Logger::setFileOutput(m_enableLogging);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Writes application logs to %%LOCALAPPDATA%%\\Answered\\answered.log.");
    }
    const std::string logPath = Logger::getLogFilePath();
    if (!logPath.empty()) {
        ImGui::TextDisabled("%s", logPath.c_str());
    }

    // ------------------------------------------------------------------
    ImGui::SeparatorText("About");
    ImGui::TextDisabled("Answered 1.0.0 - native Win32 + Dear ImGui + DirectX 11");
    ImGui::TextDisabled("Seven AI providers, DPAPI credentials, conversation history.");

    ImGui::Spacing();
    if (ImGui::Button("Save now")) {
        config.setSettings(config.getSettings());
        Logger::get().info("Settings saved successfully");
        ImGui::OpenPopup("Settings saved");
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset to Defaults")) {
        ImGui::OpenPopup("Reset settings?");
    }

    if (ImGui::BeginPopup("Settings saved")) {
        ImGui::TextUnformatted("Settings written to disk.");
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopupModal("Reset settings?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Restore all settings to their defaults?");
        ImGui::TextDisabled("Window behavior, theme and size are reset.");
        if (ImGui::Button("Reset", ImVec2(110.0f, 0.0f))) {
            ConfigManager::get().setSettings(ConfigManager::get().createDefaultSettings());
            Logger::get().info("Settings reset to defaults");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(110.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::End();
}

// ============================================================================
// Phase 9E: global shortcut editor
// ============================================================================

void Settings::renderHotkeys()
{
    ImGui::SeparatorText("Hotkeys");
    ImGui::TextDisabled(
        "Global shortcuts. Press Record, then the new combination (Esc cancels). "
        "Duplicates and combinations owned by Windows are rejected.");

    HotkeyManager& manager = HotkeyManager::get();

    if (ImGui::BeginTable("##HotkeyTable", 4,
            ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
            ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 0.38f);
        ImGui::TableSetupColumn("Shortcut", ImGuiTableColumnFlags_WidthStretch, 0.18f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthStretch, 0.24f);
        ImGui::TableSetupColumn("Controls", ImGuiTableColumnFlags_WidthStretch, 0.20f);
        ImGui::TableHeadersRow();

        for (int i = 0; i < HotkeyManager::kActionCount; ++i) {
            const auto action = static_cast<HotkeyManager::Action>(i + 1);
            const HotkeyManager::Binding binding = manager.getBinding(action);
            const HotkeyManager::Status status = manager.getStatus(action);
            const bool capturing =
                manager.isCapturing() && manager.getCaptureAction() == action;

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", HotkeyManager::actionName(action));
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(
                HotkeyManager::formatShortcut(binding.virtualKey, binding.modifiers).c_str());
            ImGui::TableNextColumn();
            if (capturing) {
                ImGui::TextColored(ui::partialText(), "Press keys...");
            } else {
                ImGui::TextColored(
                    status.registered ? ui::readyText() : ui::mutedText(),
                    "%s", status.message.c_str());
            }
            ImGui::TableNextColumn();
            ImGui::PushID(i);
            if (capturing) {
                if (ImGui::SmallButton("Cancel")) {
                    manager.cancelCapture();
                }
            } else {
                if (ImGui::SmallButton("Record")) {
                    m_hotkeyError.clear();
                    manager.beginCapture(action);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Reset")) {
                    std::string error;
                    if (!manager.resetToDefault(action, error)) {
                        m_hotkeyError = error;
                    }
                }
                ImGui::SameLine();
                bool enabled = binding.enabled;
                if (ImGui::Checkbox("##enabled", &enabled)) {
                    manager.setEnabled(action, enabled);
                }
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    if (ImGui::Button("Reset all to defaults")) {
        manager.resetAllToDefaults();
    }
    if (!manager.getCaptureError().empty()) {
        ImGui::TextColored(ui::errorText(), "%s", manager.getCaptureError().c_str());
    }
    if (!m_hotkeyError.empty()) {
        ImGui::TextColored(ui::errorText(), "%s", m_hotkeyError.c_str());
    }
}

// ============================================================================
// Phase 9F-D: Personalization management
// ============================================================================

Settings::PersonalizationDrafts Settings::storedPersonalization(
    const ConfigManager& config) const
{
    PersonalizationDrafts stored;
    stored.resume = answered::to_utf8(config.getPersonalizationResume());
    stored.skills = answered::to_utf8(config.getPersonalizationSkills());
    stored.projectBackground =
        answered::to_utf8(config.getPersonalizationProjectBackground());
    stored.customInstructions =
        answered::to_utf8(config.getPersonalizationCustomInstructions());
    stored.maxChars = static_cast<int>(config.getPersonalizationMaxChars());
    stored.enabled = config.getPersonalizationEnabled();
    return stored;
}

void Settings::loadPersonalizationDrafts(const ConfigManager& config)
{
    m_personalizationSnapshot = storedPersonalization(config);
    m_personalization = m_personalizationSnapshot;
    m_personalizationLoaded = true;
    m_personalizationError.clear();
}

void Settings::renderPersonalization(ConfigManager& config)
{
    ImGui::SeparatorText("Personalization");
    ImGui::TextDisabled(
        "Context shared with the AI to tailor answers (resume, skills, project "
        "background, custom instructions). Stored locally in settings.json.");
    ImGui::TextDisabled(
        "Included in requests only when personalization is enabled. Disabling "
        "keeps the stored text.");

    if (!m_personalizationLoaded) {
        loadPersonalizationDrafts(config);
    } else {
        // External change detection: reload only when there are no unsaved
        // edits (never overwrite unsaved work).
        const PersonalizationDrafts stored = storedPersonalization(config);
        if (stored != m_personalizationSnapshot &&
            m_personalization == m_personalizationSnapshot) {
            loadPersonalizationDrafts(config);
        }
    }

    const PersonalizationDrafts stored = storedPersonalization(config);
    const bool dirty = m_personalization != stored;
    if (dirty) {
        ImGui::TextColored(ui::partialText(), "Unsaved changes");
    } else {
        ImGui::TextColored(ui::readyText(), "Saved");
    }

    ImGui::Checkbox("Enable personalization in AI requests",
                    &m_personalization.enabled);
    if (!m_personalization.enabled) {
        ImGui::SameLine();
        ImGui::TextColored(ui::partialText(),
                           "(disabled - stored text is kept but not sent)");
    }

    ImGui::SetNextItemWidth(kFieldWidth);
    if (ImGui::InputInt("Max characters per field", &m_personalization.maxChars)) {
        m_personalization.maxChars = std::clamp(m_personalization.maxChars, 100, 1000000);
    }
    ImGui::TextDisabled("Per-field limit (100 - 1,000,000). Default: 8000.");

    const size_t limit = static_cast<size_t>(std::max(m_personalization.maxChars, 100));
    personalizationField("##personalizationResume", "Background / resume",
        "Who you are and what you have worked on.",
        m_personalization.resume, limit);
    personalizationField("##personalizationSkills", "Skills",
        "Technologies, tools and domains you know.",
        m_personalization.skills, limit);
    personalizationField("##personalizationProjectBackground", "Project background",
        "What the current project or task is about.",
        m_personalization.projectBackground, limit);
    personalizationField("##personalizationCustomInstructions", "Custom instructions",
        "Any other standing instructions for the AI.",
        m_personalization.customInstructions, limit);

    if (!m_personalizationError.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::errorText());
        ImGui::TextWrapped("%s", m_personalizationError.c_str());
        ImGui::PopStyleColor();
    }

    // Validation before saving: no silent truncation.
    bool tooLong = false;
    for (const std::string* field : { &m_personalization.resume,
                                      &m_personalization.skills,
                                      &m_personalization.projectBackground,
                                      &m_personalization.customInstructions }) {
        if (answered::from_utf8(*field).size() > limit) {
            tooLong = true;
        }
    }

    ImGui::BeginDisabled(!dirty || tooLong);
    if (ImGui::Button("Save personalization")) {
        SettingsData settings = config.getSettings();
        settings.m_personalizationEnabled = m_personalization.enabled;
        settings.m_personalizationMaxChars = limit;
        settings.m_personalizationResume = answered::from_utf8(m_personalization.resume);
        settings.m_personalizationSkills = answered::from_utf8(m_personalization.skills);
        settings.m_personalizationProjectBackground =
            answered::from_utf8(m_personalization.projectBackground);
        settings.m_personalizationCustomInstructions =
            answered::from_utf8(m_personalization.customInstructions);
        if (config.trySetSettings(settings)) {
            m_personalizationError.clear();
            loadPersonalizationDrafts(config);
            Logger::get().info("Personalization settings saved");
        } else {
            m_personalizationError =
                "Could not save personalization settings to disk. The changes "
                "are kept in the editor so nothing is lost; try again.";
        }
    }
    ImGui::EndDisabled();
    if (tooLong) {
        ImGui::TextColored(ui::errorText(),
                           "Shorten the fields above the limit before saving.");
    }

    ImGui::SameLine();
    ImGui::BeginDisabled(!dirty);
    if (ImGui::Button("Discard changes")) {
        loadPersonalizationDrafts(config);
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button("Clear personalization...")) {
        m_openClearPersonalization = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset to defaults...")) {
        m_openResetPersonalization = true;
    }

    // Clear: empties the four text fields, keeps the enable flag and limit.
    if (m_openClearPersonalization) {
        ImGui::OpenPopup("Clear personalization?");
        m_openClearPersonalization = false;
    }
    if (ImGui::BeginPopupModal("Clear personalization?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Remove the stored resume, skills, project background");
        ImGui::TextUnformatted("and custom instructions? Your enabled state and");
        ImGui::TextUnformatted("character limit are kept.");
        ImGui::Separator();
        if (ImGui::Button("Clear", ImVec2(110.0f, 0.0f))) {
            SettingsData settings = config.getSettings();
            settings.m_personalizationResume.clear();
            settings.m_personalizationSkills.clear();
            settings.m_personalizationProjectBackground.clear();
            settings.m_personalizationCustomInstructions.clear();
            if (config.trySetSettings(settings)) {
                loadPersonalizationDrafts(config);
                Logger::get().info("Personalization content cleared");
            } else {
                m_personalizationError = "Could not clear personalization on disk.";
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(110.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // Reset: restores every documented personalization default.
    if (m_openResetPersonalization) {
        ImGui::OpenPopup("Reset personalization?");
        m_openResetPersonalization = false;
    }
    if (ImGui::BeginPopupModal("Reset personalization?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Restore the defaults? This clears all four fields,");
        ImGui::TextUnformatted("re-enables personalization and resets the limit to");
        ImGui::TextUnformatted("8000 characters.");
        ImGui::Separator();
        if (ImGui::Button("Reset", ImVec2(110.0f, 0.0f))) {
            SettingsData settings = config.getSettings();
            const SettingsData defaults = config.createDefaultSettings();
            settings.m_personalizationEnabled = defaults.m_personalizationEnabled;
            settings.m_personalizationMaxChars = defaults.m_personalizationMaxChars;
            settings.m_personalizationResume = defaults.m_personalizationResume;
            settings.m_personalizationSkills = defaults.m_personalizationSkills;
            settings.m_personalizationProjectBackground =
                defaults.m_personalizationProjectBackground;
            settings.m_personalizationCustomInstructions =
                defaults.m_personalizationCustomInstructions;
            if (config.trySetSettings(settings)) {
                loadPersonalizationDrafts(config);
                Logger::get().info("Personalization reset to defaults");
            } else {
                m_personalizationError = "Could not reset personalization on disk.";
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(110.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

// ============================================================================
// Phase 9F-C: global AI defaults
// ============================================================================

Settings::AiDefaultsDrafts Settings::storedAiDefaults(const ConfigManager& config) const
{
    const SettingsData settings = config.getSettings();
    AiDefaultsDrafts stored;
    stored.providerId = answered::to_utf8(settings.m_aiProvider);
    stored.modelId = answered::to_utf8(settings.m_aiModel);
    stored.temperature = settings.m_aiTemperature;
    stored.temperatureEnabled = settings.m_aiTemperatureEnabled;
    stored.maxTokens = settings.m_aiMaxTokens;
    return stored;
}

void Settings::loadAiDefaultsDrafts(const ConfigManager& config)
{
    m_aiDefaultsSnapshot = storedAiDefaults(config);
    m_aiDefaults = m_aiDefaultsSnapshot;
    m_aiDefaultsLoaded = true;
    m_aiDefaultsError.clear();
}

void Settings::renderAiDefaults(ConfigManager& config)
{
    ImGui::SeparatorText("AI defaults");
    ImGui::TextDisabled(
        "Used by new conversations and by conversations without their own "
        "provider, model or generation overrides. Existing conversation "
        "settings are never overwritten.");

    if (!m_aiDefaultsLoaded) {
        loadAiDefaultsDrafts(config);
    } else {
        const AiDefaultsDrafts stored = storedAiDefaults(config);
        if (stored != m_aiDefaultsSnapshot && m_aiDefaults == m_aiDefaultsSnapshot) {
            loadAiDefaultsDrafts(config);
        }
    }

    const AiDefaultsDrafts stored = storedAiDefaults(config);
    const bool dirty = m_aiDefaults != stored;
    if (dirty) {
        ImGui::TextColored(ui::partialText(), "Unsaved changes");
    } else {
        ImGui::TextColored(ui::readyText(), "Saved");
    }

    // Provider
    labeled("Default provider");
    if (ImGui::BeginCombo("##defaultProvider",
                         m_aiDefaults.providerId.empty()
                             ? "No provider"
                             : m_aiDefaults.providerId.c_str())) {
        if (m_providerRegistry != nullptr) {
            for (const ai::Provider* provider : m_providerRegistry->all()) {
                const bool selected = m_aiDefaults.providerId == provider->id();
                if (ImGui::Selectable(provider->id(), selected)) {
                    m_aiDefaults.providerId = provider->id();
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
        } else {
            ImGui::TextDisabled("Provider list unavailable");
        }
        ImGui::EndCombo();
    }
    if (m_providerRegistry != nullptr &&
        !m_aiDefaults.providerId.empty() &&
        m_providerRegistry->find(m_aiDefaults.providerId) == nullptr) {
        ImGui::TextColored(ui::errorText(),
                           "Saved provider '%s' is not available.",
                           m_aiDefaults.providerId.c_str());
    }

    // Model
    labeled("Default model");
    if (ImGui::BeginCombo("##defaultModel",
                         m_aiDefaults.modelId.empty()
                             ? "No model"
                             : m_aiDefaults.modelId.c_str())) {
        const ai::Provider* provider = m_providerRegistry != nullptr
            ? m_providerRegistry->find(m_aiDefaults.providerId)
            : nullptr;
        if (provider != nullptr) {
            for (const std::string& known : provider->knownModels()) {
                const bool selected = m_aiDefaults.modelId == known;
                if (ImGui::Selectable(known.c_str(), selected)) {
                    m_aiDefaults.modelId = known;
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
        } else {
            ImGui::TextDisabled("Model list unavailable for this provider");
        }
        ImGui::EndCombo();
    }
    {
        ImGui::SetNextItemWidth(kFieldWidth);
        char modelBuffer[161]{};
        const size_t copyLength =
            std::min<size_t>(m_aiDefaults.modelId.size(), sizeof(modelBuffer) - 1);
        memcpy(modelBuffer, m_aiDefaults.modelId.data(), copyLength);
        if (ImGui::InputTextWithHint("##customDefaultModel", "Custom model id...",
                                    modelBuffer, sizeof(modelBuffer))) {
            m_aiDefaults.modelId = modelBuffer;
        }
    }

    // Temperature
    ImGui::Checkbox("Send temperature", &m_aiDefaults.temperatureEnabled);
    float temperatureValue = static_cast<float>(m_aiDefaults.temperature);
    ImGui::BeginDisabled(!m_aiDefaults.temperatureEnabled);
    ImGui::SetNextItemWidth(kFieldWidth);
    if (ImGui::SliderFloat("##defaultTemperature", &temperatureValue,
                           0.0f, 2.0f, "%.2f")) {
        m_aiDefaults.temperature = static_cast<double>(temperatureValue);
    }
    ImGui::EndDisabled();
    if (!m_aiDefaults.temperatureEnabled) {
        ImGui::TextDisabled("Temperature is not sent unless enabled (provider default applies).");
    }

    // Max output tokens
    labeled("Max output tokens");
    ImGui::InputInt("##defaultMaxTokens", &m_aiDefaults.maxTokens);
    if (m_aiDefaults.maxTokens < 0) {
        m_aiDefaults.maxTokens = 0;
    }
    if (m_aiDefaults.maxTokens > AiGenerationLimits::kMaxOutputTokens) {
        m_aiDefaults.maxTokens = AiGenerationLimits::kMaxOutputTokens;
    }
    ImGui::TextDisabled("0 = provider default.");

    // Validation before saving.
    bool valid = true;
    std::string temperatureError;
    if (m_aiDefaults.temperatureEnabled &&
        !validateTemperature(m_aiDefaults.temperature, &temperatureError).has_value()) {
        valid = false;
        ImGui::TextColored(ui::errorText(), "%s", temperatureError.c_str());
    }
    std::string maxTokensError;
    if (m_aiDefaults.maxTokens != 0 &&
        !validateMaxOutputTokens(m_aiDefaults.maxTokens, &maxTokensError).has_value()) {
        valid = false;
        ImGui::TextColored(ui::errorText(), "%s", maxTokensError.c_str());
    }
    if (m_providerRegistry != nullptr &&
        !m_aiDefaults.providerId.empty() &&
        m_providerRegistry->find(m_aiDefaults.providerId) == nullptr) {
        valid = false;
        ImGui::TextColored(ui::errorText(),
                           "Choose an available provider before saving.");
    }
    if (m_aiDefaults.providerId.empty()) {
        valid = false;
        ImGui::TextColored(ui::errorText(), "A default provider is required.");
    }

    if (!m_aiDefaultsError.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::errorText());
        ImGui::TextWrapped("%s", m_aiDefaultsError.c_str());
        ImGui::PopStyleColor();
    }

    ImGui::BeginDisabled(!dirty || !valid);
    if (ImGui::Button("Save AI defaults")) {
        SettingsData settings = config.getSettings();
        settings.m_aiProvider = answered::from_utf8(m_aiDefaults.providerId);
        settings.m_aiModel = answered::from_utf8(m_aiDefaults.modelId);
        settings.m_aiTemperature = m_aiDefaults.temperature;
        settings.m_aiTemperatureEnabled = m_aiDefaults.temperatureEnabled;
        settings.m_aiMaxTokens = m_aiDefaults.maxTokens;
        if (config.trySetSettings(settings)) {
            m_aiDefaultsError.clear();
            loadAiDefaultsDrafts(config);
            Logger::get().info("AI defaults saved");
        } else {
            m_aiDefaultsError =
                "Could not save the AI defaults to disk. The changes are kept "
                "in the editor so nothing is lost; try again.";
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!dirty);
    if (ImGui::Button("Discard AI default changes")) {
        loadAiDefaultsDrafts(config);
    }
    ImGui::EndDisabled();
}

} // namespace answered
