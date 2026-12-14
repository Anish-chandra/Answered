#include "pch.h"
#include "windows/WindowExplorer.h"

#include <windows.h>
#include <string>
#include <vector>
#include <algorithm>
#include <iostream>
#include <cwctype>

namespace answered {



// Static callback for EnumWindows - passes 'this' via LPARAM
BOOL CALLBACK WindowEnumerator::WindowEnumProc(HWND hwnd, LPARAM lParam)
{
    WindowEnumerator* self = reinterpret_cast<WindowEnumerator*>(lParam);
    if (!self) return TRUE;

    // Get window text
    wchar_t title[1024]{};
    GetWindowTextW(hwnd, title, _countof(title));

    if (title[0] == L'\0') {
        return TRUE; // Skip windows with no title
    }

    // Get process ID
    DWORD pid{0};
    GetWindowThreadProcessId(hwnd, &pid);

    // Get visibility status
    BOOL isVisible = IsWindowVisible(hwnd);

    // Get window style
    DWORD style = GetWindowLongW(hwnd, GWL_STYLE);
    bool isChild = (style & WS_CHILDWINDOW) != 0;
    bool isVisibleStyle = (style & WS_VISIBLE) != 0;

    WindowInfo info{};
    info.m_hwnd = hwnd;
    info.m_title = title;
    info.m_pid = pid;
    info.m_isVisible = (isVisible != FALSE);
    info.m_isChild = isChild;
    info.m_isVisibleStyle = isVisibleStyle;

    // Try to get the module name / executable path
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (hProcess) {
        wchar_t exePath[MAX_PATH]{};
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(hProcess, 0, exePath, &size)) {
            wcscpy_s(info.m_exePath, exePath);
        }
        CloseHandle(hProcess);
    }

    self->m_windows.push_back(info);
    return TRUE;
}

void WindowEnumerator::update()
{
    m_windows.clear();
    EnumWindows(WindowEnumerator::WindowEnumProc, reinterpret_cast<LPARAM>(this));

    // Sort by window title
    std::sort(m_windows.begin(), m_windows.end(),
        [](const WindowInfo& a, const WindowInfo& b) {
            return a.m_title < b.m_title;
        });

    Logger::get().debug("Window enumeration complete, found " + std::to_string(m_windows.size()) + " windows");
}

std::vector<WindowInfo> WindowEnumerator::getWindows() const
{
    return m_windows;
}

std::vector<WindowInfo> WindowEnumerator::searchWindows(const std::wstring& searchTerm) const
{
    std::vector<WindowInfo> results;
    if (searchTerm.empty()) {
        return getWindows();
    }

    for (const auto& win : m_windows) {
        std::wstring titleLower = win.m_title;
        std::wstring termLower = searchTerm;
        // Case-insensitive search
        for (auto& c : titleLower) c = static_cast<wchar_t>(::towlower(c));
        for (auto& c : termLower) c = static_cast<wchar_t>(::towlower(c));

        if (titleLower.find(termLower) != std::wstring::npos) {
            results.push_back(win);
        }
    }

    return results;
}

bool WindowEnumerator::refresh()
{
    m_windows.clear();
    update();
    return !m_windows.empty();
}

} // namespace answered
