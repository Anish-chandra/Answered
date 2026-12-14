#include "pch.h"
#include "windows/DeviceMonitor.h"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <string>
#include <vector>
#include <iostream>
#include <cwctype>

#pragma comment(lib, "mfplay.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfplat.lib")

namespace answered {



void DeviceMonitor::update()
{
    m_devices.clear();

    // Initialize Media Foundation
    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    if (FAILED(hr)) {
        Logger::get().warn("Failed to initialize Media Foundation, hr=0x" + std::to_string(hr));
        return;
    }

    IMFAttributes* pAttributes = nullptr;
    hr = MFCreateAttributes(&pAttributes, 1);
    if (SUCCEEDED(hr)) {
        // Enumerate video capture devices
        pAttributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
        IMFActivate** ppDevices = nullptr;
        UINT32 count = 0;
        hr = MFEnumDeviceSources(pAttributes, &ppDevices, &count);
        if (SUCCEEDED(hr)) {
            for (UINT32 i = 0; i < count; ++i) {
                WCHAR* friendlyName = nullptr;
                UINT32 nameLen = 0;
                if (SUCCEEDED(ppDevices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &friendlyName, &nameLen))) {
                    m_devices.push_back({friendlyName, DeviceType::Camera});
                    CoTaskMemFree(friendlyName);
                }
                ppDevices[i]->Release();
            }
            CoTaskMemFree(ppDevices);
        }

        // Enumerate audio capture devices
        pAttributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_AUDCAP_GUID);
        ppDevices = nullptr;
        count = 0;
        hr = MFEnumDeviceSources(pAttributes, &ppDevices, &count);
        if (SUCCEEDED(hr)) {
            for (UINT32 i = 0; i < count; ++i) {
                WCHAR* friendlyName = nullptr;
                UINT32 nameLen = 0;
                if (SUCCEEDED(ppDevices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &friendlyName, &nameLen))) {
                    m_devices.push_back({friendlyName, DeviceType::Microphone});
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
    std::sort(m_devices.begin(), m_devices.end(),
        [](const DeviceInfo& a, const DeviceInfo& b) {
            return a.name < b.name;
        });

    Logger::get().debug("Device enumeration complete, found " + std::to_string(m_devices.size()) + " devices");
}

std::vector<DeviceInfo> DeviceMonitor::getDevices() const
{
    return m_devices;
}

std::vector<DeviceInfo> DeviceMonitor::searchDevices(const std::wstring& searchTerm) const
{
    std::vector<DeviceInfo> results;
    if (searchTerm.empty()) {
        return getDevices();
    }

    for (const auto& dev : m_devices) {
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

bool DeviceMonitor::refresh()
{
    m_devices.clear();
    update();
    return !m_devices.empty();
}

} // namespace answered
