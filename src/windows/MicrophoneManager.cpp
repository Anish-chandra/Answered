#include "pch.h"
#include "windows/MicrophoneManager.h"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <string>
#include <vector>
#include <iostream>

#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfplat.lib")

namespace answered {



void MicrophoneManager::update()
{
    m_microphones.clear();

    // Initialize Media Foundation
    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    if (FAILED(hr)) {
        Logger::get().warn("Failed to initialize Media Foundation, hr=0x" + std::to_string(hr));
        return;
    }

    IMFAttributes* pAttributes = nullptr;
    hr = MFCreateAttributes(&pAttributes, 1);
    if (SUCCEEDED(hr)) {
        // Enumerate audio capture devices
        pAttributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_AUDCAP_GUID);
        IMFActivate** ppDevices = nullptr;
        UINT32 count = 0;
        hr = MFEnumDeviceSources(pAttributes, &ppDevices, &count);
        if (SUCCEEDED(hr)) {
            for (UINT32 i = 0; i < count; ++i) {
                WCHAR* friendlyName = nullptr;
                UINT32 nameLen = 0;
                if (SUCCEEDED(ppDevices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &friendlyName, &nameLen))) {
                    std::wstring name = friendlyName;
                    // Filter out non-microphone devices
                    if (name.find(L"Mic") != std::wstring::npos ||
                        name.find(L"Audio") != std::wstring::npos ||
                        name.find(L"Capture") != std::wstring::npos) {
                        m_microphones.push_back({name, DeviceType::Microphone});
                    } else {
                        m_microphones.push_back({name, DeviceType::Other});
                    }
                    CoTaskMemFree(friendlyName);
                }
                ppDevices[i]->Release();
            }
            CoTaskMemFree(ppDevices);
        }

        pAttributes->Release();
    }

    MFShutdown();

    // Sort by name
    std::sort(m_microphones.begin(), m_microphones.end(),
        [](const DeviceInfo& a, const DeviceInfo& b) {
            return a.name < b.name;
        });

    Logger::get().debug("Microphone enumeration complete, found " + std::to_string(m_microphones.size()) + " devices");
}

std::vector<DeviceInfo> MicrophoneManager::getDevices() const
{
    return m_microphones;
}

std::vector<DeviceInfo> MicrophoneManager::searchDevices(const std::wstring& searchTerm) const
{
    std::vector<DeviceInfo> results;
    if (searchTerm.empty()) {
        return getDevices();
    }

    for (const auto& dev : m_microphones) {
        std::wstring nameLower = dev.name;
        std::wstring termLower = searchTerm;
        for (auto& c : nameLower) c = static_cast<wchar_t>(::towlower(c));
        for (auto& c : termLower) c = static_cast<wchar_t>(::towlower(c));

        if (nameLower.find(termLower) != std::wstring::npos) {
            results.push_back(dev);
        }
    }

    return results;
}

bool MicrophoneManager::refresh()
{
    m_microphones.clear();
    update();
    return !m_microphones.empty();
}

} // namespace answered
