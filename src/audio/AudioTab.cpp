#include "pch.h"
#include "audio/AudioTab.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "ui/Theme.h"

namespace answered::audio {

namespace {

std::string clockText(uint64_t timestampMs)
{
    const time_t seconds = static_cast<time_t>(timestampMs / 1000u);
    tm local{};
    localtime_s(&local, &seconds);
    char buffer[16]{};
    std::snprintf(buffer, sizeof(buffer), "%02d:%02d:%02d", local.tm_hour,
                  local.tm_min, local.tm_sec);
    return buffer;
}

std::string deviceLabel(const AudioDeviceInfo& device)
{
    return device.name + (device.isDefault ? " (default)" : "");
}

// Selectable device combo with a "System default" entry.
void deviceCombo(const char* label, const std::vector<AudioDeviceInfo>& devices,
                 std::string* selected)
{
    const AudioDeviceInfo* current = nullptr;
    for (const AudioDeviceInfo& device : devices) {
        if (device.id == *selected) {
            current = &device;
        }
    }
    if (ImGui::BeginCombo(label, current != nullptr
            ? deviceLabel(*current).c_str() : "System default")) {
        if (ImGui::Selectable("System default", selected->empty())) {
            selected->clear();
        }
        for (const AudioDeviceInfo& device : devices) {
            if (ImGui::Selectable(deviceLabel(device).c_str(),
                                  device.id == *selected)) {
                *selected = device.id;
            }
        }
        ImGui::EndCombo();
    }
}

} // namespace

AudioTab::AudioTab() = default;

AudioTab::~AudioTab()
{
    shutdown();
}

void AudioTab::initialize(ai::AiEngine* ai, ai::CredentialStore* credentials,
                          ConversationManager* conversations,
                          AiProfileManager* profiles)
{
    m_session.initialize(ai, credentials, conversations, profiles);
}

void AudioTab::shutdown()
{
    m_session.shutdown();
}

void AudioTab::update()
{
    m_session.update(0);
}

bool AudioTab::handlesRequest(uint64_t id) const
{
    return m_session.handlesRequest(id);
}

void AudioTab::onEngineEvent(const ai::StreamEvent& event)
{
    m_session.onEngineEvent(event);
}

void AudioTab::toggleListening()
{
    m_session.toggle();
}

void AudioTab::setOpenSettingsCallback(std::function<void()> callback)
{
    m_openSettings = std::move(callback);
}

void AudioTab::loadDevicesIfNeeded()
{
    if (m_devicesLoaded) {
        return;
    }
    m_captureDevices = m_session.captureDevices();
    m_renderDevices = m_session.renderDevices();
    m_devicesLoaded = true;
}

void AudioTab::render()
{
    loadDevicesIfNeeded();
    renderProviderStatus();
    ImGui::Separator();
    renderDevices();
    renderRecordingControls();
    ImGui::Separator();
    renderSettings();
    ImGui::Separator();
    renderLog();
    renderSuggestion();
}

void AudioTab::renderProviderStatus()
{
    ImGui::TextUnformatted("Transcription providers");
    ImGui::SameLine();
    if (m_openSettings) {
        if (ImGui::SmallButton("Settings")) {
            m_openSettings();
        }
    } else {
        ImGui::TextDisabled("(configure keys in Ask -> Configure)");
    }

    const std::vector<TranscriptionProviderInfo> providers = m_session.providerStatus();
    for (const TranscriptionProviderInfo& provider : providers) {
        ImGui::TextUnformatted(provider.name.c_str());
        ImGui::SameLine();
        if (!provider.supported) {
            ImGui::TextColored(ui::mutedText(), "Unsupported");
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", provider.note.c_str());
            }
        } else if (provider.hasCredential) {
            ImGui::TextColored(ui::readyText(), "Configured");
        } else {
            ImGui::TextColored(ui::mutedText(), "Not configured");
        }
    }
    ImGui::TextDisabled("Active provider: %s",
                        m_session.activeProviderName().c_str());
}

void AudioTab::renderDevices()
{
    AudioSettings& settings = m_session.settings();
    ImGui::TextUnformatted("Audio input");
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh")) {
        m_devicesLoaded = false;
        loadDevicesIfNeeded();
    }

    ImGui::Checkbox("Distinguish interviewer's voice from mine (2 sources)",
                    &settings.twoSourceMode);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Interviewer audio is captured from system playback (loopback),\n"
            "your voice from the microphone. Only interviewer questions\n"
            "trigger AI responses.");
    }

    if (settings.twoSourceMode) {
        deviceCombo("Interviewer output", m_renderDevices,
                    &settings.interviewerDeviceId);
        deviceCombo("My microphone", m_captureDevices,
                    &settings.microphoneDeviceId);
    } else {
        deviceCombo("Single source device", m_captureDevices,
                    &settings.singleSourceDeviceId);
        int role = settings.singleSourceIsInterviewer ? 0 : 1;
        if (ImGui::Combo("Source role", &role,
                         "Interviewer (submits questions)\0You (log only)\0")) {
            settings.singleSourceIsInterviewer = role == 0;
        }
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        m_session.saveSettings();
    }
}

void AudioTab::renderRecordingControls()
{
    const bool recording = m_session.isRecording();

    if (recording) {
        ImGui::PushStyleColor(ImGuiCol_Button, ui::errorText());
        if (ImGui::Button("Listening... (Tap to Stop)", ImVec2(-FLT_MIN, 42.0f))) {
            m_session.stop(true);
        }
        ImGui::PopStyleColor();
        ImGui::TextColored(ui::errorText(), "REC - audio capture is active");
    } else {
        if (ImGui::Button("Tap to Record", ImVec2(-FLT_MIN, 42.0f))) {
            std::string error;
            if (!m_session.start(&error)) {
                m_error = error;
            }
        }
    }

    ImGui::ProgressBar(m_session.systemLevel(), ImVec2(150.0f, 0.0f), "System");
    ImGui::SameLine();
    ImGui::ProgressBar(m_session.microphoneLevel(), ImVec2(150.0f, 0.0f), "Mic");

    ImGui::TextDisabled("%s", m_session.statusText().c_str());
    if (!m_session.lastError().empty()) {
        ImGui::TextColored(ui::errorText(), "%s", m_session.lastError().c_str());
    }
    if (!m_error.empty()) {
        ImGui::TextColored(ui::errorText(), "%s", m_error.c_str());
    }
}

void AudioTab::renderSettings()
{
    AudioSettings& settings = m_session.settings();

    static const int kSilenceOptions[] = { 1000, 1800, 2500, 3500 };
    static const char* kSilenceLabels[] = {
        "1.0 s", "1.8 s (Balanced)", "2.5 s", "3.5 s"
    };
    int silenceIndex = 1;
    for (int i = 0; i < 4; ++i) {
        if (settings.silenceMs == kSilenceOptions[i]) {
            silenceIndex = i;
        }
    }
    ImGui::SetNextItemWidth(180.0f);
    if (ImGui::Combo("Silence threshold", &silenceIndex, kSilenceLabels, 4)) {
        settings.silenceMs = kSilenceOptions[silenceIndex];
        m_session.saveSettings();
    }

    int languageIndex = 0;
    if (settings.language == "en") languageIndex = 1;
    else if (settings.language == "en-IN") languageIndex = 2;
    else if (settings.language == "hi") languageIndex = 3;
    static const char* kLanguages[] = {
        "Auto-detect", "English (US)", "English (India)", "Hindi"
    };
    ImGui::SetNextItemWidth(180.0f);
    if (ImGui::Combo("Language", &languageIndex, kLanguages, 4)) {
        switch (languageIndex) {
        case 1: settings.language = "en"; break;
        case 2: settings.language = "en-IN"; break;
        case 3: settings.language = "hi"; break;
        default: settings.language.clear(); break;
        }
        m_session.saveSettings();
    }

    int providerIndex = 0;
    if (settings.preferredProvider == "groq") providerIndex = 1;
    else if (settings.preferredProvider == "openai") providerIndex = 2;
    static const char* kProviders[] = { "Auto (Groq, then OpenAI)", "Groq", "OpenAI" };
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::Combo("Preferred provider", &providerIndex, kProviders, 3)) {
        settings.preferredProvider =
            providerIndex == 1 ? "groq" : providerIndex == 2 ? "openai" : "";
        m_session.saveSettings();
    }
    if (ImGui::Checkbox("Fall back on provider errors", &settings.fallbackEnabled)) {
        m_session.saveSettings();
    }
    if (ImGui::Checkbox("Automatically submit interviewer questions",
                        &settings.autoSubmitQuestions)) {
        m_session.saveSettings();
    }
}

void AudioTab::renderLog()
{
    ImGui::TextUnformatted("Transcription log");
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) {
        m_openClearLog = true;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%d entries",
                        static_cast<int>(m_session.log().size()));

    ImGui::BeginChild("##AudioLog", ImVec2(0.0f, 170.0f), true,
                      ImGuiWindowFlags_HorizontalScrollbar);
    for (const AudioLogEntry& entry : m_session.log()) {
        ImGui::TextDisabled("%s",
            clockText(entry.timestampMs).c_str());
        ImGui::SameLine();
        ImVec4 color = entry.speaker == Speaker::Interviewer
            ? ui::accentText()
            : entry.speaker == Speaker::You ? ui::readyText() : ui::mutedText();
        if (entry.isError) color = ui::errorText();
        if (entry.isQuestion) color = ui::partialText();
        ImGui::TextColored(color, "%s:", speakerName(entry.speaker));
        ImGui::SameLine();
        ImGui::TextWrapped("%s", entry.text.c_str());
    }
    if (m_session.log().empty()) {
        ImGui::TextDisabled(
            "No transcription yet. Configure a provider and tap Record.");
    }
    ImGui::EndChild();

    if (m_openClearLog) {
        ImGui::OpenPopup("Clear audio log?");
        m_openClearLog = false;
    }
    if (ImGui::BeginPopupModal("Clear audio log?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(
            "The current audio log and detected questions will be cleared.\n"
            "Saved conversations are not deleted.");
        ImGui::Separator();
        if (ImGui::Button("Clear", ImVec2(100.0f, 0.0f))) {
            m_session.clearLog();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void AudioTab::renderSuggestion()
{
    ImGui::TextUnformatted("AI suggestion");
    ImGui::SameLine();
    if (!m_session.lastDetectedQuestion().empty()) {
        if (ImGui::SmallButton("Answer last question")) {
            m_session.answerLastDetectedQuestion();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Copy")) {
            ImGui::SetClipboardText(m_session.aiAnswerText().c_str());
        }
    }
    if (m_session.aiStreaming()) {
        ImGui::TextColored(ui::partialText(), "Generating...");
    }
    if (!m_session.aiError().empty()) {
        ImGui::TextColored(ui::errorText(), "%s", m_session.aiError().c_str());
    }
    ImGui::BeginChild("##AudioSuggestion", ImVec2(0.0f, 110.0f), true);
    if (m_session.aiAnswerText().empty()) {
        ImGui::TextDisabled(
            "Answers appear here. The question is detected from the interviewer stream only.");
    } else {
        ImGui::TextWrapped("%s", m_session.aiAnswerText().c_str());
    }
    ImGui::EndChild();
}

} // namespace answered::audio
