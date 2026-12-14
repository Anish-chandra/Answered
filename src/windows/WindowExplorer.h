#pragma once

#include <string>
#include <vector>
#include <windows.h>

#include "Logger.h"

namespace answered {

struct WindowInfo {
    HWND m_hwnd{nullptr};
    std::wstring m_title;
    DWORD m_pid{0};
    bool m_isVisible{false};
    bool m_isChild{false};
    bool m_isVisibleStyle{false};
    wchar_t m_exePath[MAX_PATH]{};
};

class WindowEnumerator
{
public:
    WindowEnumerator() = default;
    virtual ~WindowEnumerator() = default;

    void update();
    std::vector<WindowInfo> getWindows() const;
    std::vector<WindowInfo> searchWindows(const std::wstring& searchTerm) const;
    bool refresh();

private:
    std::vector<WindowInfo> m_windows;

    // Static callback for EnumWindows
    static BOOL CALLBACK WindowEnumProc(HWND hwnd, LPARAM lParam);
};

} // namespace answered