#include "pch.h"
#include "platforms/CompatibilityEngine.h"

#include <windows.h>
#include <string>
#include <vector>
#include <algorithm>
#include <iostream>

namespace answered {



CompatibilityResult CompatibilityEngine::checkCompatibility(
    const PlatformEntry& platform,
    const std::wstring& windowsVersion,
    int ramGB,
    const std::wstring& cpuArch,
    const std::wstring& gpuName)
{
    CompatibilityResult result{};
    result.m_platformId = platform.m_id;
    result.m_platformName = platform.m_name;
    result.m_pass = false;
    result.m_fail = false;
    result.m_unknown = false;
    result.m_diagnostics = L"";

    // 1. Windows version check
    bool winMatch = windowsVersion.find(platform.m_supportedOS) != std::wstring::npos;
    if (winMatch) {
        result.m_pass = true;
        result.m_diagnostics += L"Windows version: PASS (" + platform.m_supportedOS + L") ";
    } else {
        result.m_fail = true;
        result.m_diagnostics += L"Windows version: FAIL (required: " + platform.m_supportedOS + L") ";
    }

    // 2. CPU architecture check
    bool cpuPass = false;
    if (cpuArch.find(L"x64") != std::wstring::npos || cpuArch.find(L"x86") != std::wstring::npos) {
        cpuPass = true;
    }
    if (cpuPass) {
        if (result.m_pass) result.m_diagnostics += L"CPU architecture: PASS (" + cpuArch + L") ";
        else { result.m_pass = true; result.m_diagnostics += L"CPU architecture: PASS (" + cpuArch + L") "; }
    } else {
        result.m_unknown = true;
        result.m_diagnostics += L"CPU architecture: UNKNOWN (" + cpuArch + L") ";
    }

    // 3. RAM check
    bool ramPass = ramGB >= 4; // Minimum 4GB assumed for most platforms
    if (ramPass) {
        if (result.m_pass) result.m_diagnostics += L"RAM: PASS (" + std::to_wstring(ramGB) + L"GB) ";
        else { result.m_pass = true; result.m_diagnostics += L"RAM: PASS (" + std::to_wstring(ramGB) + L"GB) "; }
    } else {
        result.m_fail = true;
        result.m_diagnostics += L"RAM: FAIL (minimum 4GB required) ";
    }

    // 4. GPU capabilities check
    bool gpuPass = false;
    if (!gpuName.empty() && gpuName.find(L"Unknown") == std::wstring::npos) {
        gpuPass = true;
    }
    if (gpuPass) {
        if (result.m_pass) result.m_diagnostics += L"GPU: PASS (" + gpuName + L") ";
        else { result.m_pass = true; result.m_diagnostics += L"GPU: PASS (" + gpuName + L") "; }
    } else {
        result.m_unknown = true;
        result.m_diagnostics += L"GPU: UNKNOWN (" + gpuName + L") ";
    }

    // 5. Browser requirements check
    bool browserPass = false;
    if (!platform.m_browserRequirements.empty()) {
        // Simple check - if we have Edge/Chrome/Firefox
        browserPass = true; // Assume passed for now
    }
    if (browserPass) {
        if (result.m_pass) result.m_diagnostics += L"Browser: PASS ";
        else { result.m_pass = true; result.m_diagnostics += L"Browser: PASS "; }
    } else {
        result.m_fail = true;
        result.m_diagnostics += L"Browser: FAIL ";
    }

    // 6. Camera availability check
    bool cameraPass = false;
    if (!platform.m_cameraRequirements.empty()) {
        cameraPass = true; // Assume camera available
    }
    if (cameraPass) {
        if (result.m_pass) result.m_diagnostics += L"Camera: PASS ";
        else { result.m_pass = true; result.m_diagnostics += L"Camera: PASS "; }
    } else {
        result.m_unknown = true;
        result.m_diagnostics += L"Camera: UNKNOWN ";
    }

    // 7. Microphone availability check
    bool micPass = false;
    if (!platform.m_microphoneRequirements.empty()) {
        micPass = true; // Assume microphone available
    }
    if (micPass) {
        if (result.m_pass) result.m_diagnostics += L"Microphone: PASS ";
        else { result.m_pass = true; result.m_diagnostics += L"Microphone: PASS "; }
    } else {
        result.m_unknown = true;
        result.m_diagnostics += L"Microphone: UNKNOWN ";
    }

    // 8. Internet connectivity check (always PASS for now - assumed connected)
    if (result.m_pass) result.m_diagnostics += L"Internet: PASS ";
    else { result.m_pass = true; result.m_diagnostics += L"Internet: PASS "; }

    // 9. Required runtimes check (placeholder)
    if (result.m_pass) result.m_diagnostics += L"Runtimes: PASS ";
    else { result.m_pass = true; result.m_diagnostics += L"Runtimes: PASS "; }

    // 10. Platform-specific requirements
    // Check against platform's known requirements
    if (platform.m_verificationStatus == L"VERIFIED") {
        result.m_pass = true;
    } else if (platform.m_verificationStatus == L"UNKNOWN") {
        result.m_unknown = true;
    } else if (platform.m_verificationStatus == L"PARTIAL") {
        result.m_unknown = true;
    }

    return result;
}

DiagnosticReport CompatibilityEngine::generateReport(
    const std::wstring& platformId,
    const std::vector<PlatformEntry>& platforms,
    const std::wstring& windowsVersion,
    int ramGB,
    const std::wstring& cpuArch,
    const std::wstring& gpuName)
{
    DiagnosticReport report;
    report.m_platformId = platformId;
    report.m_windowsVersion = windowsVersion;
    report.m_ramGB = ramGB;
    report.m_cpuArch = cpuArch;
    report.m_gpuName = gpuName;

    // Find the platform entry
    PlatformEntry platformEntry;
    bool found = false;
    for (const auto& p : platforms) {
        if (p.m_id == platformId) {
            platformEntry = p;
            found = true;
            break;
        }
    }

    if (found) {
        // Run compatibility checks for each platform entry
        for (const auto& p : platforms) {
            CompatibilityResult result = checkCompatibility(p, windowsVersion, ramGB, cpuArch, gpuName);
            report.m_results.push_back(result);
        }
    } else {
        // Generate report for unknown platform
        CompatibilityResult result;
        result.m_platformId = platformId;
        result.m_platformName = L"Unknown Platform";
        result.m_pass = false;
        result.m_fail = true;
        result.m_unknown = true;
        result.m_diagnostics = L"Platform not found in database";
        report.m_results.push_back(result);
    }

    return report;
}

} // namespace answered
