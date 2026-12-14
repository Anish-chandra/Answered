#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "audio/AudioSession.h"

namespace answered::audio {

// ImGui surface for the Assistant Audio tab: provider status, device
// selection, dual-source recording, silence/language settings and the live
// transcription log.
class AudioTab
{
public:
    AudioTab();
    ~AudioTab();

    void initialize(ai::AiEngine* ai, ai::CredentialStore* credentials,
                    ConversationManager* conversations,
                    AiProfileManager* profiles);
    void shutdown();

    // Per-frame work (transcription polling, AI routing) even while hidden.
    void update();
    void render();

    bool handlesRequest(uint64_t id) const;
    void onEngineEvent(const ai::StreamEvent& event);

    // Hotkey: start/stop listening.
    void toggleListening();

    // Called when the user presses the provider settings shortcut.
    void setOpenSettingsCallback(std::function<void()> callback);

private:
    void renderProviderStatus();
    void renderDevices();
    void renderRecordingControls();
    void renderSettings();
    void renderLog();
    void renderSuggestion();
    void loadDevicesIfNeeded();

    AudioSession m_session;
    std::vector<AudioDeviceInfo> m_captureDevices;
    std::vector<AudioDeviceInfo> m_renderDevices;
    bool m_devicesLoaded{false};
    bool m_openClearLog{false};
    std::string m_error;
    std::function<void()> m_openSettings;
};

} // namespace answered::audio
