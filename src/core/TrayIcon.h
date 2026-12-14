#pragma once

#include <windows.h>
#include <shellapi.h>

#include <string>

namespace answered {

// Owns the single Shell_NotifyIcon entry for the application.
//
// The icon is created once per process. create() is idempotent, so a second
// call can never add a duplicate icon, and destroy() removes the entry on
// shutdown. Mouse callbacks are delivered to the owner window as
// WM_APP + 0x11D (see WndProc in main.cpp).
class TrayIcon
{
public:
    TrayIcon() = default;
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    bool create(HWND owner, HINSTANCE instance);
    void destroy();
    bool isCreated() const { return m_created; }

    void setTooltip(const std::wstring& text);

private:
    NOTIFYICONDATAW m_nid{};
    bool m_created{false};
};

} // namespace answered
