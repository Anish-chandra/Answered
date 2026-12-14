#include "pch.h"
#include "windows/ProcessExplorer.h"

#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <string>
#include <vector>
#include <algorithm>
#include <iostream>
#include <cwctype>

#pragma comment(lib, "psapi.lib")

namespace answered {



void ProcessExplorer::update()
{
    m_processes.clear();

    // Take snapshot of all processes
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE) {
        Logger::get().warn("Failed to create process snapshot");
        return;
    }

    PROCESSENTRY32W pe32{};
    pe32.dwSize = sizeof(PROCESSENTRY32W);

    if (Process32FirstW(hSnapshot, &pe32)) {
        do {
            ProcessInfo info{};
            info.m_pid = pe32.th32ProcessID;
            info.m_ppid = pe32.th32ParentProcessID;
            
            // Copy process name
            wcsncpy_s(info.m_name, _countof(info.m_name), pe32.szExeFile, _TRUNCATE);

            // Get executable path if permitted
            HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, info.m_pid);
            if (hProcess) {
                wchar_t exePath[MAX_PATH] = {0};
                if (GetModuleFileNameExW(hProcess, nullptr, exePath, MAX_PATH)) {
                    wcscpy_s(info.m_exePath, exePath);
                }
                CloseHandle(hProcess);
            }

            m_processes.push_back(info);
        } while (Process32NextW(hSnapshot, &pe32));
    }

    CloseHandle(hSnapshot);

    // Sort by process name
    std::sort(m_processes.begin(), m_processes.end(),
        [](const ProcessInfo& a, const ProcessInfo& b) {
            return wcscmp(a.m_name, b.m_name) < 0;
        });

    Logger::get().debug("Process enumeration complete, found " + std::to_string(m_processes.size()) + " processes");
}

std::vector<ProcessExplorer::ProcessInfo> ProcessExplorer::getProcesses() const
{
    return m_processes;
}

std::vector<ProcessExplorer::ProcessInfo> ProcessExplorer::searchProcesses(const std::wstring& searchTerm) const
{
    std::vector<ProcessInfo> results;
    if (searchTerm.empty()) {
        return getProcesses();
    }

    for (const auto& proc : m_processes) {
        // Case-insensitive search in process name
        std::wstring nameLower = proc.m_name;
        std::wstring termLower = searchTerm;
        // Convert to lowercase using towlower
        for (auto& c : nameLower) c = static_cast<wchar_t>(::towlower(c));
        for (auto& c : termLower) c = static_cast<wchar_t>(::towlower(c));

        if (nameLower.find(termLower) != std::wstring::npos) {
            results.push_back(proc);
        }
    }

    return results;
}

bool ProcessExplorer::refresh()
{
    m_processes.clear();
    update();
    return !m_processes.empty();
}

} // namespace answered
