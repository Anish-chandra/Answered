#include "pch.h"
#include "interview/InterviewUI.h"

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/ConfigManager.h"
#include "core/Utf8.h"
#include "ui/Theme.h"

namespace answered::interview {

namespace {

uint64_t nowMilliseconds()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

int InputTextResizeCallback(ImGuiInputTextCallbackData* data)
{
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* value = static_cast<std::string*>(data->UserData);
        value->resize(static_cast<size_t>(data->BufTextLen));
        data->Buf = value->data();
    }
    return 0;
}

std::string formatDuration(uint64_t timestampMs, uint64_t sessionStartMs)
{
    if (sessionStartMs == 0 || timestampMs < sessionStartMs) {
        return "00:00";
    }
    const uint64_t seconds = (timestampMs - sessionStartMs) / 1000u;
    char buffer[16]{};
    std::snprintf(buffer, sizeof(buffer), "%02llu:%02llu",
                  static_cast<unsigned long long>(seconds / 60u),
                  static_cast<unsigned long long>(seconds % 60u));
    return buffer;
}

ImVec4 speakerColor(Speaker speaker)
{
    switch (speaker) {
    case Speaker::Interviewer: return ui::accentText();
    case Speaker::You:         return ui::readyText();
    case Speaker::System:      return ui::mutedText();
    }
    return ui::mutedText();
}

// Multiline std::string input with the resize-callback pattern.
bool multilineInput(const char* id, std::string* value, const ImVec2& size,
                    const char* hint = nullptr)
{
    if (value->capacity() < value->size() + 16) {
        value->reserve(value->size() + 16);
    }
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool changed = ImGui::InputTextMultiline(
        id, value->data(), value->capacity() + 1, size,
        ImGuiInputTextFlags_CallbackResize, InputTextResizeCallback, value);
    if (hint != nullptr && value->empty()) {
        ImGui::GetWindowDrawList()->AddText(
            ImVec2(pos.x + 4.0f, pos.y + 4.0f),
            ImGui::GetColorU32(ImGuiCol_TextDisabled), hint);
    }
    return changed;
}

} // namespace

InterviewUI::InterviewUI() = default;

InterviewUI::~InterviewUI()
{
    shutdown();
}

void InterviewUI::initialize(ai::AiEngine* ai, ConversationManager* conversations,
                             AiProfileManager* profiles, const std::string& appDir,
                             HWND owner)
{
    m_hwnd = owner;
    m_engine.initialize(ai, conversations, profiles, appDir);
    m_initialized = true;

    const InterviewSettings& settings = m_engine.settings();
    std::strncpy(m_pythonPath, settings.moonshinePython.c_str(),
                 sizeof(m_pythonPath) - 1);
    std::strncpy(m_modelPath, settings.moonshineModelPath.c_str(),
                 sizeof(m_modelPath) - 1);
}

void InterviewUI::shutdown()
{
    if (!m_initialized) {
        return;
    }
    m_engine.shutdown();
    m_initialized = false;
}

bool InterviewUI::handlesRequest(uint64_t id) const
{
    return m_engine.handlesRequest(id);
}

void InterviewUI::update()
{
    if (m_initialized) {
        m_engine.update(nowMilliseconds());
    }
}

void InterviewUI::onEngineEvent(const ai::StreamEvent& event)
{
    m_engine.onEngineEvent(event);
}

void InterviewUI::toggleSession()
{
    if (m_initialized) {
        m_engine.toggleSession();
    }
}

void InterviewUI::answerLastQuestion()
{
    if (m_initialized && !m_engine.lastQuestion().empty()) {
        m_engine.requestAnswer(m_engine.lastQuestion());
    }
}

void InterviewUI::loadDevicesIfNeeded()
{
    if (m_devicesLoaded) {
        return;
    }
    m_captureDevices = m_engine.captureDevices();
    m_renderDevices = m_engine.renderDevices();
    m_devicesLoaded = true;
}

void InterviewUI::render()
{
    if (!m_initialized) {
        ImGui::TextDisabled("Interview Mode is not available.");
        return;
    }
    loadDevicesIfNeeded();

    renderSessionControls();
    ImGui::Separator();

    if (ImGui::BeginTabBar("##InterviewTabs")) {
        if (ImGui::BeginTabItem("Live")) {
            renderTranscript();
            renderSuggestionCard();
            if (ImGui::CollapsingHeader("Context & Profile")) {
                renderContextEditor();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Practice")) {
            renderPractice();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Settings")) {
            renderSettings();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void InterviewUI::renderSessionControls()
{
    InterviewSettings& settings = m_engine.settings();
    const SessionState state = m_engine.state();
    const bool active = state == SessionState::Active;
    const bool paused = state == SessionState::Paused;

    ImGui::TextColored(active ? ui::readyText()
                       : paused ? ui::partialText() : ui::mutedText(),
                       "%s", active ? "Recording" : paused ? "Paused" : "Idle");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", m_engine.sttStatus().message.c_str());

    if (!active && !paused) {
        if (ImGui::Button("Start live coaching")) {
            std::string error;
            if (!m_engine.startSession(InterviewMode::LiveCoaching, &error)) {
                m_error = error;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Start practice")) {
            std::string error;
            if (!m_engine.startSession(InterviewMode::Practice, &error)) {
                m_error = error;
            }
        }
    } else if (active) {
        if (ImGui::Button("Pause")) {
            m_engine.pauseSession();
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop")) {
            m_engine.stopSession();
        }
    } else {
        if (ImGui::Button("Resume")) {
            m_engine.resumeSession();
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop")) {
            m_engine.stopSession();
        }
    }
    ImGui::SameLine();
    ImGui::Checkbox("Auto-suggest", &settings.automaticAnswers);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        m_engine.saveSettings();
    }

    ImGui::ProgressBar(m_engine.microphoneLevel(), ImVec2(140.0f, 0.0f), "Mic");
    ImGui::SameLine();
    ImGui::ProgressBar(m_engine.systemLevel(), ImVec2(140.0f, 0.0f), "System");

    if (!m_engine.sessionError().empty()) {
        ImGui::TextColored(ui::errorText(), "%s", m_engine.sessionError().c_str());
    }
    if (!m_error.empty()) {
        ImGui::TextColored(ui::errorText(), "%s", m_error.c_str());
    }
}

void InterviewUI::renderTranscript()
{
    ImGui::TextUnformatted("Live transcript");
    ImGui::SameLine();
    ImGui::TextDisabled("Interviewer = system audio  |  You = microphone");
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) {
        m_openClearTranscript = true;
    }

    const float height = std::clamp(ImGui::GetContentRegionAvail().y * 0.34f,
                                   110.0f, 280.0f);
    ImGui::BeginChild("##Transcript", ImVec2(0.0f, height), true,
                      ImGuiWindowFlags_HorizontalScrollbar);
    const bool wasAtBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f;
    ImGui::SetWindowFontScale(std::clamp(m_engine.settings().transcriptFontScale,
                                        0.7f, 2.0f));
    const std::vector<TranscriptEntry>& entries = m_engine.transcript().entries();
    for (const TranscriptEntry& entry : entries) {
        ImGui::TextDisabled("%s",
            formatDuration(entry.timestampMs, m_engine.sessionStartedMs()).c_str());
        ImGui::SameLine();
        ImGui::TextColored(speakerColor(entry.speaker), "%s:",
                           speakerName(entry.speaker));
        ImGui::SameLine();
        if (entry.isQuestion) {
            ImGui::TextColored(ui::partialText(), "%s", entry.text.c_str());
        } else if (!entry.isFinal) {
            ImGui::TextColored(ui::mutedText(), "%s ...", entry.text.c_str());
        } else {
            ImGui::TextWrapped("%s", entry.text.c_str());
        }
    }
    if (entries.empty()) {
        ImGui::TextDisabled("No transcript yet. Start a session to capture audio.");
    }
    // Follow the tail only when the user has not scrolled up.
    const size_t entryCount = entries.size();
    if (entryCount > 0 && (wasAtBottom || m_lastTranscriptCount == 0)) {
        ImGui::SetScrollHereY(1.0f);
    }
    m_lastTranscriptCount = entryCount;
    ImGui::EndChild();

    if (m_openClearTranscript) {
        ImGui::OpenPopup("Clear transcript?");
        m_openClearTranscript = false;
    }
    if (ImGui::BeginPopupModal("Clear transcript?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(
            "The current transcript will be cleared.\nSaved conversations are not deleted.");
        ImGui::Separator();
        if (ImGui::Button("Clear", ImVec2(100.0f, 0.0f))) {
            m_engine.clearTranscript();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void InterviewUI::renderSuggestionCard()
{
    ImGui::SeparatorText("AI suggestion");

    if (m_engine.answerStreaming()) {
        ImGui::TextColored(ui::partialText(), "Generating...");
        ImGui::SameLine();
        if (ImGui::SmallButton("Stop")) {
            m_engine.cancelAnswer();
        }
    } else if (!m_engine.answerError().empty()) {
        ImGui::TextColored(ui::errorText(), "%s", m_engine.answerError().c_str());
    } else {
        ImGui::TextDisabled("Ready");
    }

    if (ImGui::SmallButton("Answer last question")) {
        if (!m_engine.lastQuestion().empty()) {
            m_engine.requestAnswer(m_engine.lastQuestion());
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Copy")) {
        ImGui::SetClipboardText(m_engine.answerText().c_str());
    }
    if (!m_engine.lastQuestion().empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("Last question: %s", m_engine.lastQuestion().c_str());
    }

    ImGui::BeginChild("##AnswerCard", ImVec2(0.0f, 140.0f), true);
    if (m_engine.answerText().empty()) {
        ImGui::TextDisabled("Suggestions appear here (TL;DR, key points, follow-up).");
    } else {
        ImGui::TextWrapped("%s", m_engine.answerText().c_str());
    }
    ImGui::EndChild();

    // Previous suggestions stay available for the whole session.
    const auto& history = m_engine.suggestionHistory();
    if (!history.empty() && ImGui::CollapsingHeader("Previous suggestions")) {
        for (size_t i = history.size(); i > 0; --i) {
            const auto& item = history[i - 1];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TextDisabled("Q: %s", item.first.c_str());
            ImGui::TextWrapped("%s", item.second.c_str());
            if (ImGui::SmallButton("Copy")) {
                ImGui::SetClipboardText(item.second.c_str());
            }
            ImGui::Separator();
            ImGui::PopID();
        }
    }
}

void InterviewUI::renderContextEditor()
{
    InterviewProfile& profile = m_engine.profile();

    ImGui::TextDisabled(
        "Prepared once and reused in every suggestion. Never logged.");
    ImGui::TextUnformatted("Target role");
    multilineInput("##profileRole", &profile.targetRole, ImVec2(0, 28), "e.g. Senior C++ Engineer");
    ImGui::TextUnformatted("Company");
    multilineInput("##profileCompany", &profile.company, ImVec2(0, 28), "Company name");
    ImGui::TextUnformatted("Tech stack");
    multilineInput("##profileStack", &profile.techStack, ImVec2(0, 42), "C++, Windows, DirectX, ...");
    ImGui::TextUnformatted("Resume");
    multilineInput("##profileResume", &profile.resume, ImVec2(0, 90), "Paste the resume text");
    ImGui::TextUnformatted("Projects and experience");
    multilineInput("##profileProjects", &profile.projects, ImVec2(0, 70), "Projects you can discuss");
    ImGui::TextUnformatted("Job description");
    multilineInput("##profileJd", &profile.jobDescription, ImVec2(0, 70), "Paste the job description");
    ImGui::TextUnformatted("Additional notes");
    multilineInput("##profileNotes", &profile.notes, ImVec2(0, 44), "Anything else");

    if (ImGui::Button("Save context")) {
        m_engine.saveProfile();
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear context")) {
        profile = InterviewProfile{};
    }
}

void InterviewUI::renderSettings()
{
    InterviewSettings& settings = m_engine.settings();

    ImGui::SeparatorText("Transcription engine");
    ImGui::SetNextItemWidth(240.0f);
    ImGui::Combo("Engine", &m_engineIndex, "Moonshine (local, CPU)\0");
    const SttStatus status = m_engine.sttStatus();
    ImGui::TextColored(status.available ? ui::readyText() : ui::partialText(),
                       "%s", status.message.c_str());
    ImGui::TextWrapped(
        "Requires 'pip install moonshine-voice' and a downloaded model directory. "
        "Answered never installs packages or downloads models automatically.");

    ImGui::SetNextItemWidth(240.0f);
    ImGui::InputText("Python executable", m_pythonPath, sizeof(m_pythonPath));
    ImGui::SetNextItemWidth(360.0f);
    ImGui::InputText("Moonshine model directory", m_modelPath, sizeof(m_modelPath));

    ImGui::SeparatorText("Audio devices");
    auto deviceCombo = [](const char* label, const std::vector<AudioDeviceInfo>& devices,
                          std::string* selected) {
        const AudioDeviceInfo* current = nullptr;
        for (const AudioDeviceInfo& device : devices) {
            if (device.id == *selected) {
                current = &device;
            }
        }
        if (ImGui::BeginCombo(label, current ? current->name.c_str() : "System default")) {
            if (ImGui::Selectable("System default", selected->empty())) {
                selected->clear();
            }
            for (const AudioDeviceInfo& device : devices) {
                const std::string name = device.name +
                    (device.isDefault ? " (default)" : "");
                if (ImGui::Selectable(name.c_str(), device.id == *selected)) {
                    *selected = device.id;
                }
            }
            ImGui::EndCombo();
        }
    };
    deviceCombo("Microphone", m_captureDevices, &settings.microphoneDeviceId);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        m_engine.saveSettings();
    }
    deviceCombo("System audio (loopback)", m_renderDevices, &settings.systemAudioDeviceId);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        m_engine.saveSettings();
    }
    if (ImGui::Button("Refresh devices")) {
        m_devicesLoaded = false;
        loadDevicesIfNeeded();
    }

    ImGui::SeparatorText("Behavior");
    ImGui::Checkbox("Automatic answer suggestions", &settings.automaticAnswers);
    ImGui::SliderInt("Question sensitivity", &settings.questionSensitivity, 0, 100);
    ImGui::SliderInt("Silence before question (ms)", &settings.silenceMs, 500, 4000);
    ImGui::SliderFloat("Transcript font scale", &settings.transcriptFontScale,
                       0.7f, 2.0f, "%.2f");
    ImGui::Checkbox("Persist interview sessions", &settings.persistSessions);
    ImGui::Checkbox(
        "I have consent to record interviews (required for live coaching)",
        &settings.consentAcknowledged);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        m_engine.saveSettings();
    }
    ImGui::Combo("Practice difficulty", &settings.practiceDifficulty,
                 "Easy\0Medium\0Hard\0");
    ImGui::Checkbox("Behavioral practice", &settings.behavioralPractice);
    ImGui::BeginDisabled(true);
    bool tts = settings.ttsEnabled;
    ImGui::Checkbox("Text-to-speech playback", &tts);
    ImGui::EndDisabled();
    ImGui::TextDisabled("TTS is not implemented in this build.");

    if (ImGui::Button("Save settings")) {
        settings.moonshinePython = m_pythonPath;
        settings.moonshineModelPath = m_modelPath;
        m_engine.saveSettings();
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear session data")) {
        m_openClearSessionData = true;
    }
    if (m_openClearSessionData) {
        ImGui::OpenPopup("Clear session data?");
        m_openClearSessionData = false;
    }
    if (ImGui::BeginPopupModal("Clear session data?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(
            "Clears the interview context profile and the current transcript.\n"
            "Saved conversations are not deleted.");
        ImGui::Separator();
        if (ImGui::Button("Clear", ImVec2(100.0f, 0.0f))) {
            m_engine.profile() = InterviewProfile{};
            m_engine.saveProfile();
            m_engine.clearTranscript();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void InterviewUI::renderPractice()
{
    InterviewSettings& settings = m_engine.settings();

    ImGui::TextUnformatted("Mock interview practice");
    ImGui::TextDisabled(
        "The AI asks a question, you answer (text or microphone), the AI evaluates.");
    ImGui::Checkbox("Behavioral", &settings.behavioralPractice);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120.0f);
    ImGui::Combo("##difficulty", &settings.practiceDifficulty, "Easy\0Medium\0Hard\0");

    if (ImGui::Button("New question")) {
        m_engine.requestPracticeQuestion();
    }
    ImGui::SameLine();
    if (m_engine.answerStreaming()) {
        ImGui::TextColored(ui::partialText(), "Generating...");
        ImGui::SameLine();
        if (ImGui::SmallButton("Stop")) {
            m_engine.cancelAnswer();
        }
    }

    if (!m_engine.practiceQuestion().empty()) {
        ImGui::SeparatorText("Question");
        ImGui::TextWrapped("%s", m_engine.practiceQuestion().c_str());
    }

    ImGui::SeparatorText("Your answer");
    multilineInput("##practiceAnswer", &m_answerDraft, ImVec2(0.0f, 90.0f),
                   "Type your answer (or speak and let the transcript capture it)");
    if (ImGui::Button("Use latest transcript")) {
        // Reuse what the microphone already transcribed for the "You" speaker.
        const auto& entries = m_engine.transcript().entries();
        for (size_t i = entries.size(); i > 0; --i) {
            if (entries[i - 1].speaker == Speaker::You) {
                m_answerDraft = entries[i - 1].text;
                break;
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Evaluate answer")) {
        m_engine.submitPracticeAnswer(m_answerDraft);
        m_answerDraft.clear();
    }

    if (!m_engine.practiceFeedback().empty()) {
        ImGui::SeparatorText("Feedback");
        ImGui::TextWrapped("%s", m_engine.practiceFeedback().c_str());
        for (const std::string& strength : m_engine.practiceStrengths()) {
            ImGui::BulletText("%s", strength.c_str());
        }
        for (const std::string& improvement : m_engine.practiceImprovements()) {
            ImGui::BulletText("%s", improvement.c_str());
        }
    }
}

} // namespace answered::interview
