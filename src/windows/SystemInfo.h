#pragma once

#include <string>
#include <memory>

#include "Logger.h"

namespace answered {

class SystemInfo
{
public:
    SystemInfo() = default;
    virtual ~SystemInfo() = default;

    void update();

    // Windows version info
    std::wstring getWindowsVersion() const;
    std::wstring getWindowsBuild() const;
    std::wstring getWindowsArch() const;

    // RAM info
    std::wstring getTotalRAM() const;
    std::wstring getAvailableRAM() const;

    // System uptime
    std::wstring getSystemUptime() const;

    // CPU info
    std::wstring getCPUModel() const;
    std::wstring getCPUArch() const;

    // GPU info
    std::wstring getGPUName() const;
    std::wstring getDirectXCapabilities() const;
    std::wstring getDisplayResolution() const;

private:
    void getGPUInformation();

    // Windows version
    std::wstring m_windowsVersion{L"Unknown"};
    std::wstring m_windowsBuild{L"0"};
    std::wstring m_windowsArch{L"Unknown"};

    // RAM
    std::wstring m_totalRAM{L"0"};
    std::wstring m_availableRAM{L"0"};

    // System uptime
    std::wstring m_systemUptime{L"Unknown"};

    // CPU
    std::wstring m_cpuModel{L"Unknown"};
    std::wstring m_cpuArch{L"Unknown"};

    // GPU
    std::wstring m_gpuName{L"Unknown"};
    std::wstring m_dxCapabilities{L"Unknown"};
    std::wstring m_displayResolution{L"Unknown"};
};

} // namespace answered