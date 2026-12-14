#include "pch.h"
#include "audio/WasapiAudioCapture.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/Utf8.h"
#include "interview/PcmConverter.h"

#pragma comment(lib, "ole32.lib")

namespace answered::audio {

namespace {

using Microsoft::WRL::ComPtr;

class ComScope
{
public:
    ComScope()
    {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        m_shouldUninitialize = SUCCEEDED(hr);
        m_usable = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
    }
    ~ComScope()
    {
        if (m_shouldUninitialize) {
            ::CoUninitialize();
        }
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
    bool usable() const { return m_usable; }

private:
    bool m_shouldUninitialize{false};
    bool m_usable{false};
};

std::wstring widen(const std::string& value)
{
    return answered::from_utf8(value);
}

bool isFloatFormat(const WAVEFORMATEX* format)
{
    if (format == nullptr) {
        return false;
    }
    if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
        return true;
    }
    if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        format->cbSize >= 22) {
        const auto* extended = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format);
        return ::IsEqualGUID(extended->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
    }
    return false;
}

std::vector<AudioDeviceInfo> listDevices(EDataFlow flow)
{
    std::vector<AudioDeviceInfo> result;
    ComScope com;
    if (!com.usable()) {
        return result;
    }
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(::CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                  CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
        return result;
    }

    std::string defaultId;
    {
        ComPtr<IMMDevice> defaultDevice;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eConsole,
                                                          &defaultDevice))) {
            LPWSTR id = nullptr;
            if (SUCCEEDED(defaultDevice->GetId(&id)) && id != nullptr) {
                defaultId = answered::to_utf8(id);
                ::CoTaskMemFree(id);
            }
        }
    }

    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE,
                                              &collection))) {
        return result;
    }
    UINT count = 0;
    if (FAILED(collection->GetCount(&count))) {
        return result;
    }
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        if (FAILED(collection->Item(i, &device))) {
            continue;
        }
        AudioDeviceInfo info;
        LPWSTR id = nullptr;
        if (SUCCEEDED(device->GetId(&id)) && id != nullptr) {
            info.id = answered::to_utf8(id);
            ::CoTaskMemFree(id);
        }
        ComPtr<IPropertyStore> properties;
        PROPVARIANT name;
        PropVariantInit(&name);
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties)) &&
            SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &name)) &&
            name.vt == VT_LPWSTR && name.pwszVal != nullptr) {
            info.name = answered::to_utf8(name.pwszVal);
        }
        ::PropVariantClear(&name);
        info.isDefault = !defaultId.empty() && info.id == defaultId;
        if (!info.id.empty()) {
            if (info.name.empty()) {
                info.name = "(unnamed audio device)";
            }
            result.push_back(std::move(info));
        }
    }
    return result;
}

} // namespace

// One capture stream. All WASAPI objects are created and destroyed on the
// worker thread.
struct WasapiAudioCapture::Stream
{
    Speaker speaker{Speaker::You};
    bool loopback{false};
    std::string deviceId;
    AudioCallback callback;

    std::thread thread;
    HANDLE startEvent{nullptr};
    HANDLE stopEvent{nullptr};
    HANDLE audioEvent{nullptr};

    std::atomic<bool> startOk{false};
    std::atomic<bool> stopRequested{false};
    std::atomic<float> level{0.0f};

    std::string startError;
    mutable std::mutex errorMutex;
    std::string runtimeError;

    ~Stream()
    {
        stop();
    }

    void setError(const std::string& error)
    {
        std::lock_guard<std::mutex> lock(errorMutex);
        runtimeError = error;
    }

    std::string error() const
    {
        std::lock_guard<std::mutex> lock(errorMutex);
        return runtimeError;
    }

    bool start(const std::string& id, bool isLoopback, Speaker streamSpeaker,
               AudioCallback streamCallback, std::string* error)
    {
        stop();
        deviceId = id;
        loopback = isLoopback;
        speaker = streamSpeaker;
        callback = std::move(streamCallback);
        stopRequested.store(false);
        startOk.store(false);
        startError.clear();
        {
            std::lock_guard<std::mutex> lock(errorMutex);
            runtimeError.clear();
        }
        level.store(0.0f);

        startEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        stopEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (startEvent == nullptr || stopEvent == nullptr) {
            if (error != nullptr) *error = "Could not create audio synchronization events.";
            cleanupEvents();
            return false;
        }

        try {
            thread = std::thread(&Stream::run, this);
        } catch (...) {
            if (error != nullptr) {
                *error = "Could not start the audio capture thread.";
            }
            cleanupEvents();
            return false;
        }
        const DWORD wait = ::WaitForSingleObject(startEvent, 4000);
        if (wait != WAIT_OBJECT_0 || !startOk.load()) {
            stop();
            if (error != nullptr) {
                *error = startError.empty() ? "Audio capture did not start." : startError;
            }
            return false;
        }
        return true;
    }

    void stop()
    {
        stopRequested.store(true);
        if (stopEvent != nullptr) {
            ::SetEvent(stopEvent);
        }
        if (thread.joinable()) {
            thread.join();
        }
        cleanupEvents();
        level.store(0.0f);
    }

    void cleanupEvents()
    {
        if (startEvent != nullptr) {
            ::CloseHandle(startEvent);
            startEvent = nullptr;
        }
        if (stopEvent != nullptr) {
            ::CloseHandle(stopEvent);
            stopEvent = nullptr;
        }
        if (audioEvent != nullptr) {
            ::CloseHandle(audioEvent);
            audioEvent = nullptr;
        }
    }

    void run()
    {
        ComScope com;
        if (!com.usable()) {
            startError = "COM could not be initialized for audio capture.";
            ::SetEvent(startEvent);
            return;
        }

        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> capture;

        HRESULT hr = ::CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                        CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
        if (FAILED(hr)) {
            startError = "Windows audio (MMDevice) is unavailable.";
            ::SetEvent(startEvent);
            return;
        }
        if (deviceId.empty()) {
            hr = enumerator->GetDefaultAudioEndpoint(loopback ? eRender : eCapture,
                                                     eConsole, &device);
        } else {
            hr = enumerator->GetDevice(widen(deviceId).c_str(), &device);
        }
        if (FAILED(hr) || !device) {
            startError = "The selected audio device is unavailable.";
            ::SetEvent(startEvent);
            return;
        }
        hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                              reinterpret_cast<void**>(client.ReleaseAndGetAddressOf()));
        if (FAILED(hr)) {
            startError = "The audio device could not be opened.";
            ::SetEvent(startEvent);
            return;
        }

        WAVEFORMATEX* mixFormat = nullptr;
        hr = client->GetMixFormat(&mixFormat);
        if (FAILED(hr) || mixFormat == nullptr) {
            startError = "The audio format could not be read.";
            ::SetEvent(startEvent);
            return;
        }

        const DWORD flags =
            (loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0) |
            AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        // 500 ms shared-mode buffer keeps loopback packets available without
        // adding latency to the microphone path.
        hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags,
                                5000000, 0, mixFormat, nullptr);
        if (FAILED(hr)) {
            ::CoTaskMemFree(mixFormat);
            startError = (hr == AUDCLNT_E_DEVICE_INVALIDATED)
                ? "The audio device was disconnected."
                : "The audio device could not be initialized (permission or format error).";
            ::SetEvent(startEvent);
            return;
        }

        audioEvent = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (audioEvent == nullptr || FAILED(client->SetEventHandle(audioEvent))) {
            ::CoTaskMemFree(mixFormat);
            startError = "The audio event could not be configured.";
            ::SetEvent(startEvent);
            return;
        }
        hr = client->GetService(IID_PPV_ARGS(&capture));
        if (FAILED(hr) || !capture) {
            ::CoTaskMemFree(mixFormat);
            startError = "The audio capture interface is unavailable.";
            ::SetEvent(startEvent);
            return;
        }

        interview::PcmConverter converter;
        const bool floatFormat = isFloatFormat(mixFormat);
        converter.configure(static_cast<int>(mixFormat->nSamplesPerSec),
                            static_cast<int>(mixFormat->nChannels), floatFormat);
        ::CoTaskMemFree(mixFormat);

        hr = client->Start();
        if (FAILED(hr)) {
            startError = "Audio capture could not start.";
            ::SetEvent(startEvent);
            return;
        }

        startOk.store(true);
        ::SetEvent(startEvent);

        HANDLE handles[2] = { audioEvent, stopEvent };
        while (!stopRequested.load()) {
            const DWORD wait = ::WaitForMultipleObjects(2, handles, FALSE, 200);
            if (wait == WAIT_OBJECT_0 + 1) {
                break;
            }
            if (wait != WAIT_OBJECT_0) {
                continue;
            }
            UINT32 packetFrames = 0;
            if (FAILED(capture->GetNextPacketSize(&packetFrames))) {
                setError("The audio device stopped responding.");
                break;
            }
            bool deviceLost = false;
            while (packetFrames > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD bufferFlags = 0;
                if (FAILED(capture->GetBuffer(&data, &frames, &bufferFlags,
                                             nullptr, nullptr))) {
                    setError("The audio device was disconnected.");
                    deviceLost = true;
                    break;
                }
                if (frames > 0) {
                    std::vector<int16_t> pcm;
                    if ((bufferFlags & AUDCLNT_BUFFERFLAGS_SILENT) != 0) {
                        pcm.assign(converter.outputSampleCount(frames), 0);
                    } else if (data != nullptr) {
                        pcm = floatFormat
                            ? converter.convertFloat(reinterpret_cast<float*>(data), frames)
                            : converter.convertInt16(reinterpret_cast<int16_t*>(data), frames);
                    }
                    if (!pcm.empty()) {
                        int peak = 0;
                        for (int16_t sample : pcm) {
                            peak = std::max(peak, std::abs(static_cast<int>(sample)));
                        }
                        const float measured = static_cast<float>(peak) / 32768.0f;
                        const float previous = level.load();
                        level.store(std::max(measured, previous * 0.75f));
                        if (callback) {
                            callback(speaker, pcm.data(), pcm.size());
                        }
                    }
                }
                capture->ReleaseBuffer(frames);
                if (FAILED(capture->GetNextPacketSize(&packetFrames))) {
                    setError("The audio device stopped responding.");
                    deviceLost = true;
                    break;
                }
            }
            if (deviceLost) {
                break;
            }
        }

        client->Stop();
    }
};

WasapiAudioCapture::WasapiAudioCapture()
    : m_microphone(std::make_unique<Stream>())
    , m_system(std::make_unique<Stream>())
{
}

WasapiAudioCapture::~WasapiAudioCapture()
{
    stop();
}

std::vector<AudioDeviceInfo> WasapiAudioCapture::listCaptureDevices()
{
    return listDevices(eCapture);
}

std::vector<AudioDeviceInfo> WasapiAudioCapture::listRenderDevices()
{
    return listDevices(eRender);
}

bool WasapiAudioCapture::start(const AudioCaptureConfig& config,
                                AudioCallback callback, std::string* error)
{
    stop();
    if (config.captureMicrophone) {
        if (!m_microphone->start(config.microphoneDeviceId, false, Speaker::You,
                                 callback, error)) {
            stop();
            return false;
        }
    }
    if (config.captureSystemAudio) {
        if (!m_system->start(config.systemAudioDeviceId, true, Speaker::Interviewer,
                             callback, error)) {
            stop();
            return false;
        }
    }
    return true;
}

void WasapiAudioCapture::stop()
{
    if (m_microphone) {
        m_microphone->stop();
    }
    if (m_system) {
        m_system->stop();
    }
}

bool WasapiAudioCapture::isRunning() const
{
    return (m_microphone && m_microphone->thread.joinable()) ||
           (m_system && m_system->thread.joinable());
}

float WasapiAudioCapture::microphoneLevel() const
{
    return m_microphone ? m_microphone->level.load() : 0.0f;
}

float WasapiAudioCapture::systemAudioLevel() const
{
    return m_system ? m_system->level.load() : 0.0f;
}

std::string WasapiAudioCapture::lastError() const
{
    if (m_microphone) {
        const std::string error = m_microphone->error();
        if (!error.empty()) {
            return error;
        }
    }
    if (m_system) {
        const std::string error = m_system->error();
        if (!error.empty()) {
            return error;
        }
    }
    return {};
}

} // namespace answered::audio
