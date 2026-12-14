#include "pch.h"
#include "core/TrayIcon.h"

#include <shellapi.h>

namespace answered {

namespace {

// Callback message delivered to the owner window for mouse events on the
// icon. WndProc (main.cpp) handles WM_APP + 0x11D.
constexpr UINT kTrayCallbackMessage = WM_APP + 0x11D;
constexpr UINT kTrayIconId = 1;

} // namespace

TrayIcon::~TrayIcon()
{
    destroy();
}

bool TrayIcon::create(HWND owner, HINSTANCE instance)
{
    if (m_created) {
        return true;
    }
    if (owner == nullptr || !::IsWindow(owner)) {
        Logger::get().warn("Cannot create the tray icon without a valid owner window");
        return false;
    }

    m_nid = {};
    m_nid.cbSize = sizeof(m_nid);
    m_nid.hWnd = owner;
    m_nid.uID = kTrayIconId;
    m_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    m_nid.uCallbackMessage = kTrayCallbackMessage;
    m_nid.hIcon = ::LoadIconW(instance, MAKEINTRESOURCEW(32512)); // IDI_APPLICATION
    if (m_nid.hIcon == nullptr) {
        m_nid.hIcon = ::LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
    }
    wcscpy_s(m_nid.szTip, L"Answered");

    if (!::Shell_NotifyIconW(NIM_ADD, &m_nid)) {
        Logger::get().warn("Failed to create the system tray icon");
        return false;
    }

    m_created = true;
    Logger::get().info("System tray icon created");
    return true;
}

void TrayIcon::destroy()
{
    if (!m_created) {
        return;
    }
    ::Shell_NotifyIconW(NIM_DELETE, &m_nid);
    m_created = false;
    Logger::get().info("System tray icon removed");
}

void TrayIcon::setTooltip(const std::wstring& text)
{
    if (!m_created) {
        return;
    }
    wcsncpy_s(m_nid.szTip, text.c_str(), _TRUNCATE);
    m_nid.uFlags = NIF_TIP;
    ::Shell_NotifyIconW(NIM_MODIFY, &m_nid);
    m_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
}

} // namespace answered
