#include "pch.h"
#include "windows/SystemInfo.h"

#include <windows.h>
#include <versionhelpers.h>
#include <iostream>
#include <string>
#include <sstream>

namespace answered {



void SystemInfo::update()
{
    // Windows version
    if (IsWindows10OrGreater()) {
        m_windowsVersion = L"Windows 10";
    } else if (IsWindows8OrGreater()) {
        m_windowsVersion = L"Windows 8";
    } else if (IsWindows7OrGreater()) {
        m_windowsVersion = L"Windows 7";
    } else {
        m_windowsVersion = L"Unknown Windows version";
    }

    // Build number for more detail
    OSVERSIONINFOEXW osvi{};
    osvi.dwOSVersionInfoSize = sizeof(osvi);
    if (GetVersionExW(reinterpret_cast<OSVERSIONINFOW*>(&osvi))) {
        m_windowsBuild = std::to_wstring(osvi.dwBuildNumber);
        // Windows 11 starts at build 22000
        if (m_windowsVersion == L"Windows 10" && osvi.dwBuildNumber >= 22000) {
            m_windowsVersion = L"Windows 11";
        }
    }

    // Architecture
    SYSTEM_INFO sysInfo;
    GetSystemInfo(&sysInfo);
    switch (sysInfo.wProcessorArchitecture) {
        case PROCESSOR_ARCHITECTURE_AMD64:
            m_windowsArch = L"x64 (AMD64)";
            break;
        case PROCESSOR_ARCHITECTURE_INTEL:
            m_windowsArch = L"x86 (IA32)";
            break;
        case PROCESSOR_ARCHITECTURE_ARM:
            m_windowsArch = L"ARM";
            break;
        case PROCESSOR_ARCHITECTURE_ARM64:
            m_windowsArch = L"ARM64";
            break;
        default:
            m_windowsArch = L"Unknown";
            break;
    }

    // CPU information
    FILETIME idleTime, kernelTime, userTime;
    if (GetSystemTimes(&idleTime, &kernelTime, &userTime)) {
        // Calculate uptime roughly
        ULARGE_INTEGER idle, kernel, user;
        idle.LowPart = idleTime.dwLowDateTime;
        idle.HighPart = idleTime.dwHighDateTime;
        kernel.LowPart = kernelTime.dwLowDateTime;
        kernel.HighPart = kernelTime.dwHighDateTime;
        user.LowPart = userTime.dwLowDateTime;
        user.HighPart = userTime.dwHighDateTime;

        ULONGLONG totalKernelUser = kernel.QuadPart + user.QuadPart;
        (void)totalKernelUser;
        // System uptime in seconds (approximate)
        m_systemUptime = L"Calculating...";
    }

    // Total RAM
    MEMORYSTATUSEX memInfo{};
    memInfo.dwLength = sizeof(memInfo);
    if (GlobalMemoryStatusEx(&memInfo)) {
        // Total physical memory in GB
        m_totalRAM = std::to_wstring(memInfo.ullTotalPhys / (1024 * 1024 * 1024));
        m_availableRAM = std::to_wstring(memInfo.ullAvailPhys / (1024 * 1024 * 1024));
    }

    // GPU information
    getGPUInformation();

    Logger::get().debug("System info updated");
}

std::wstring SystemInfo::getWindowsVersion() const
{
    return m_windowsVersion;
}

std::wstring SystemInfo::getWindowsBuild() const
{
    return m_windowsBuild;
}

std::wstring SystemInfo::getWindowsArch() const
{
    return m_windowsArch;
}

std::wstring SystemInfo::getTotalRAM() const
{
    return m_totalRAM;
}

std::wstring SystemInfo::getAvailableRAM() const
{
    return m_availableRAM;
}

std::wstring SystemInfo::getSystemUptime() const
{
    return m_systemUptime;
}

std::wstring SystemInfo::getCPUModel() const
{
    return m_cpuModel;
}

std::wstring SystemInfo::getCPUArch() const
{
    return m_cpuArch;
}

std::wstring SystemInfo::getGPUName() const
{
    return m_gpuName;
}

std::wstring SystemInfo::getDirectXCapabilities() const
{
    // Convert narrow capabilities string to wide for return
    return std::wstring(m_dxCapabilities.begin(), m_dxCapabilities.end());
}

std::wstring SystemInfo::getDisplayResolution() const
{
    return m_displayResolution;
}

void SystemInfo::getGPUInformation()
{
    // Enumerate adapters using DXGI
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr)) {
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        hr = factory->EnumAdapters(0, &adapter);
        if (SUCCEEDED(hr) && adapter) {
            DXGI_ADAPTER_DESC desc{};
            hr = adapter->GetDesc(&desc);
            if (SUCCEEDED(hr)) {
                // Build wide string GPU info
                m_dxCapabilities = L"DirectX " + 
                    std::to_wstring(desc.DedicatedVideoMemory / (1024 * 1024 * 1024)) + 
                    L"GB VRAM, " + 
                    std::to_wstring(desc.DedicatedSystemMemory / (1024 * 1024 * 1024)) + 
                    L"GB System Memory";
                m_gpuName = desc.Description;
            }
        }
    }

    if (m_gpuName == L"Unknown") {
        m_gpuName = L"No GPU detected";
        m_dxCapabilities = L"DirectX capability detection failed";
    }
}

} // namespace answered
