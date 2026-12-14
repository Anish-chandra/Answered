#pragma once

#include <string>
#include <vector>
#include <windows.h>

#include "Logger.h"
#include "platforms/PlatformDatabase.h"

namespace answered {

struct CompatibilityResult {
    std::wstring m_platformId;
    std::wstring m_platformName;
    bool m_pass;
    bool m_fail;
    bool m_unknown;
    std::wstring m_diagnostics;
};

struct DiagnosticReport {
    std::wstring m_platformId;
    std::wstring m_windowsVersion;
    int m_ramGB;
    std::wstring m_cpuArch;
    std::wstring m_gpuName;
    std::vector<CompatibilityResult> m_results;
};

class CompatibilityEngine
{
public:
    CompatibilityEngine() = default;
    virtual ~CompatibilityEngine() = default;

    CompatibilityResult checkCompatibility(
        const PlatformEntry& platform,
        const std::wstring& windowsVersion,
        int ramGB,
        const std::wstring& cpuArch,
        const std::wstring& gpuName);

    DiagnosticReport generateReport(
        const std::wstring& platformId,
        const std::vector<PlatformEntry>& platforms,
        const std::wstring& windowsVersion,
        int ramGB,
        const std::wstring& cpuArch,
        const std::wstring& gpuName);

private:
    // Helper to determine PASS/FAIL/UNKNOWN
    bool checkWindowsVersion(const std::wstring& platformOS, const std::wstring& systemVersion);
    bool checkCPUArchitecture(const std::wstring& platformArch, const std::wstring& systemArch);
    bool checkRAM(int platformMinGB, int systemGB);
    bool checkGPU(const std::wstring& platformGPU, const std::wstring& systemGPU);
};

} // namespace answered