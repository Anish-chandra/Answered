#pragma once

// Reusable HWND safety helpers.
//
// Every function revalidates the handle with IsWindow before touching it, so
// a stale HWND (destroyed window, closed application, recycled handle) can
// never reach a Win32 call. Callers that retain HWND values across frames
// must revalidate them through these helpers instead of caching validity.

#include <windows.h>

#include <string>

namespace answered::win32 {

inline bool isValidWindow(HWND hwnd)
{
    return hwnd != nullptr && ::IsWindow(hwnd) != FALSE;
}

inline bool getWindowRect(HWND hwnd, RECT* rect)
{
    if (rect == nullptr || !isValidWindow(hwnd)) {
        return false;
    }
    return ::GetWindowRect(hwnd, rect) != FALSE;
}

inline bool getClientRect(HWND hwnd, RECT* rect)
{
    if (rect == nullptr || !isValidWindow(hwnd)) {
        return false;
    }
    return ::GetClientRect(hwnd, rect) != FALSE;
}

inline bool clientToScreen(HWND hwnd, POINT* point)
{
    if (point == nullptr || !isValidWindow(hwnd)) {
        return false;
    }
    return ::ClientToScreen(hwnd, point) != FALSE;
}

inline bool screenToClient(HWND hwnd, POINT* point)
{
    if (point == nullptr || !isValidWindow(hwnd)) {
        return false;
    }
    return ::ScreenToClient(hwnd, point) != FALSE;
}

inline bool showWindow(HWND hwnd, int command)
{
    if (!isValidWindow(hwnd)) {
        return false;
    }
    ::ShowWindow(hwnd, command);
    return true;
}

// Restores a minimized/hidden window and brings it to the foreground.
// Never creates a second window.
inline bool restoreAndFocus(HWND hwnd)
{
    if (!isValidWindow(hwnd)) {
        return false;
    }
    if (::IsIconic(hwnd)) {
        ::ShowWindow(hwnd, SW_RESTORE);
    } else {
        ::ShowWindow(hwnd, SW_SHOW);
    }
    ::SetForegroundWindow(hwnd);
    return true;
}

inline std::wstring getWindowText(HWND hwnd)
{
    if (!isValidWindow(hwnd)) {
        return {};
    }
    const int length = ::GetWindowTextLengthW(hwnd);
    if (length <= 0) {
        return {};
    }
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    const int copied = ::GetWindowTextW(hwnd, text.data(), length + 1);
    text.resize(copied > 0 ? static_cast<size_t>(copied) : 0u);
    return text;
}

inline DWORD getWindowThreadProcessId(HWND hwnd, DWORD* processId = nullptr)
{
    if (!isValidWindow(hwnd)) {
        if (processId != nullptr) {
            *processId = 0;
        }
        return 0;
    }
    DWORD pid = 0;
    const DWORD threadId = ::GetWindowThreadProcessId(hwnd, &pid);
    if (processId != nullptr) {
        *processId = pid;
    }
    return threadId;
}

inline LONG_PTR getWindowLongPtr(HWND hwnd, int index)
{
    if (!isValidWindow(hwnd)) {
        return 0;
    }
    return ::GetWindowLongPtrW(hwnd, index);
}

} // namespace answered::win32
