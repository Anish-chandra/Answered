#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "interview/InterviewEngine.h"

namespace answered {

namespace ai {
class AiEngine;
}
class AiProfileManager;
class ConversationManager;

namespace interview {

// Renders the Interview Mode workspace inside the floating Assistant:
// live transcript, context/profile editor, AI suggestion card, mock-interview
// practice and settings. All long-running work lives in InterviewEngine.
class InterviewUI
{
public:
    InterviewUI();
    ~InterviewUI();

    void initialize(ai::AiEngine* ai, ConversationManager* conversations,
                    AiProfileManager* profiles, const std::string& appDir,
                    HWND owner);
    void render();
    // Per-frame work that must continue while the section is hidden.
    void update();
    void shutdown();

    // Routes AI stream events that belong to this workspace.
    bool handlesRequest(uint64_t id) const;
    void onEngineEvent(const ai::StreamEvent& event);

    // Hotkey entry points.
    void toggleSession();
    void answerLastQuestion();

private:
    void renderSessionControls();
    void renderTranscript();
    void renderSuggestionCard();
    void renderContextEditor();
    void renderSettings();
    void renderPractice();
    void loadDevicesIfNeeded();

    InterviewEngine m_engine;
    HWND m_hwnd{nullptr};
    bool m_initialized{false};
    bool m_devicesLoaded{false};
    bool m_openClearTranscript{false};
    bool m_openClearSessionData{false};
    std::vector<AudioDeviceInfo> m_captureDevices;
    std::vector<AudioDeviceInfo> m_renderDevices;
    std::string m_answerDraft;
    std::string m_error;
    int m_engineIndex{0};
    size_t m_lastTranscriptCount{0};
    char m_pythonPath[260]{};
    char m_modelPath[520]{};
};

} // namespace interview
} // namespace answered
