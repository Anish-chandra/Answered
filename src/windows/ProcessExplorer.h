#pragma once

#include <string>
#include <vector>
#include <windows.h>

#include "Logger.h"

namespace answered {

class ProcessExplorer
{
public:
    struct ProcessInfo {
        DWORD m_pid{0};
        DWORD m_ppid{0};
        wchar_t m_name[256]{};
        wchar_t m_exePath[MAX_PATH]{};
    };

    ProcessExplorer() = default;
    virtual ~ProcessExplorer() = default;

    void update();
    std::vector<ProcessInfo> getProcesses() const;
    std::vector<ProcessInfo> searchProcesses(const std::wstring& searchTerm) const;
    bool refresh();

private:
    std::vector<ProcessInfo> m_processes;
};

} // namespace answered