#pragma once

// Native WASAPI capture engine: device enumeration plus independent
// microphone (eCapture) and system-loopback (eRender + LOOPBACK) streams.
//
// This is the single WASAPI implementation used by both Interview Mode and
// the Assistant Audio tab. All COM objects live on their worker threads (MTA),
// and audio is converted to 16 kHz mono int16 with the shared PcmConverter.

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "interview/InterviewTypes.h"

namespace answered::audio {

using Speaker = answered::interview::Speaker;

struct AudioDeviceInfo
{
    std::string id;
    std::string name;
    bool isDefault{false};
};

struct AudioCaptureConfig
{
    std::string microphoneDeviceId;  // empty = default capture endpoint
    std::string systemAudioDeviceId; // empty = default render endpoint
    bool captureMicrophone{true};
    bool captureSystemAudio{true};
};

class WasapiAudioCapture
{
public:
    using AudioCallback = std::function<void(Speaker, const int16_t*, size_t)>;

    WasapiAudioCapture();
    ~WasapiAudioCapture();

    WasapiAudioCapture(const WasapiAudioCapture&) = delete;
    WasapiAudioCapture& operator=(const WasapiAudioCapture&) = delete;

    // Enumerates active endpoints. Empty when no device exists.
    static std::vector<AudioDeviceInfo> listCaptureDevices();
    static std::vector<AudioDeviceInfo> listRenderDevices();

    bool start(const AudioCaptureConfig& config, AudioCallback callback,
               std::string* error);
    void stop();
    bool isRunning() const;

    // 0..1 peak levels for the UI meters.
    float microphoneLevel() const;
    float systemAudioLevel() const;
    std::string lastError() const;

private:
    struct Stream;
    std::unique_ptr<Stream> m_microphone;
    std::unique_ptr<Stream> m_system;
};

} // namespace answered::audio
