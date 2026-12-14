#pragma once

#include <windows.h>

#include <algorithm>
#include <cmath>

#include "core/Dpi.h"

namespace answered {

// Window-management messages shared by the Win32 procedure and UI code.
inline constexpr UINT kApplyWindowSizeMessage = WM_APP + 0x11C;
inline constexpr UINT_PTR kResizeRenderTimerId = 0x11C;

// Base minimum size in 96-DPI units. The width is additionally capped at half
// of the current monitor work area so Windows Snap (Win+Left / Win+Right) can
// always produce a true half-screen window. The UI adapts its sidebar and
// dashboard at this size instead of relying on a large hard minimum.
inline constexpr float kBaseMinimumWidth = 760.0f;
inline constexpr float kBaseMinimumHeight = 560.0f;
inline constexpr LONG kMinimumVisibleWidth = 96;
inline constexpr LONG kMinimumVisibleHeight = 48;

inline bool equalRect(const RECT& a, const RECT& b)
{
    return a.left == b.left && a.top == b.top &&
           a.right == b.right && a.bottom == b.bottom;
}

inline RECT workAreaForMonitor(HMONITOR monitor)
{
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (monitor != nullptr && GetMonitorInfoW(monitor, &info)) {
        return info.rcWork;
    }

    RECT fallback{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &fallback, 0);
    if (fallback.right <= fallback.left || fallback.bottom <= fallback.top) {
        fallback = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    }
    return fallback;
}

inline HMONITOR fallbackMonitor(HWND hwnd)
{
    if (hwnd != nullptr) {
        const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
        if (monitor != nullptr) {
            return monitor;
        }
    }
    return MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
}

// Minimum outer window size, scaled by monitor DPI and the user UI scale.
// Width never exceeds half the monitor work area; height never exceeds the
// work area. This preserves usable layout protection while allowing Snap.
inline POINT minimumWindowSize(HWND hwnd, float userScale)
{
    const float scale = getWindowDpiScale(hwnd) *
        std::clamp(userScale, 0.5f, 2.0f);

    LONG width = static_cast<LONG>(std::lround(kBaseMinimumWidth * scale));
    LONG height = static_cast<LONG>(std::lround(kBaseMinimumHeight * scale));

    const HMONITOR monitor = hwnd != nullptr
        ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY)
        : fallbackMonitor(nullptr);
    const RECT work = workAreaForMonitor(monitor);
    const LONG workWidth = work.right - work.left;
    const LONG workHeight = work.bottom - work.top;

    width = std::min<LONG>(width, std::max<LONG>(320, workWidth / 2));
    height = std::min<LONG>(height, std::max<LONG>(300, workHeight));
    return POINT{ std::max<LONG>(width, 1), std::max<LONG>(height, 1) };
}

// Validates a normal (restored) window rectangle. A rectangle that is fully
// outside every monitor is recovered onto the nearest usable monitor and
// centered. When `fullyInside` is true the result is clamped entirely to the
// selected monitor work area (used for DPI-suggested rectangles and explicit
// sizing); otherwise a partially visible window is left alone.
inline RECT normalizeWindowRect(HWND hwnd, RECT rect, POINT minimum, bool fullyInside)
{
    LONG width = std::max<LONG>(rect.right - rect.left, minimum.x);
    LONG height = std::max<LONG>(rect.bottom - rect.top, minimum.y);

    // Detect an entirely off-screen rectangle before clamping its coordinates:
    // otherwise a far-away saved position would be pulled back to the virtual
    // desktop edge and look like a merely partially visible window.
    HMONITOR monitor = MonitorFromRect(&rect, MONITOR_DEFAULTTONULL);
    bool recovered = false;
    if (monitor == nullptr) {
        monitor = fallbackMonitor(hwnd);
        recovered = true;
    }

    if (!recovered) {
        const int virtualX = GetSystemMetrics(SM_XVIRTUALSCREEN);
        const int virtualY = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const LONG virtualWidth = std::max<LONG>(GetSystemMetrics(SM_CXVIRTUALSCREEN), 1);
        const LONG virtualHeight = std::max<LONG>(GetSystemMetrics(SM_CYVIRTUALSCREEN), 1);
        width = std::min<LONG>(width, virtualWidth);
        height = std::min<LONG>(height, virtualHeight);
        rect.left = std::clamp<LONG>(rect.left, virtualX, virtualX + virtualWidth - width);
        rect.top = std::clamp<LONG>(rect.top, virtualY, virtualY + virtualHeight - height);
    }

    rect.right = rect.left + width;
    rect.bottom = rect.top + height;

    const RECT work = workAreaForMonitor(monitor);
    const LONG workWidth = work.right - work.left;
    const LONG workHeight = work.bottom - work.top;
    if (workWidth <= 0 || workHeight <= 0) {
        return rect;
    }

    if (recovered) {
        width = std::min<LONG>(width, workWidth);
        height = std::min<LONG>(height, workHeight);
    }

    bool moved = recovered;
    if (!moved) {
        RECT visible{};
        if (!IntersectRect(&visible, &rect, &work) ||
            visible.right - visible.left < kMinimumVisibleWidth ||
            visible.bottom - visible.top < kMinimumVisibleHeight) {
            moved = true;
            width = std::min<LONG>(width, workWidth);
            height = std::min<LONG>(height, workHeight);
        }
    }

    if (fullyInside || moved) {
        width = std::min<LONG>(width, workWidth);
        height = std::min<LONG>(height, workHeight);
        rect.left = std::clamp<LONG>(rect.left, work.left, work.right - width);
        rect.top = std::clamp<LONG>(rect.top, work.top, work.bottom - height);
    }

    rect.right = rect.left + width;
    rect.bottom = rect.top + height;
    return rect;
}

} // namespace answered
