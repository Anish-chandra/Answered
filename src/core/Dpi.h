#pragma once

#include <windows.h>

namespace answered {
namespace detail {

// WM_DPICHANGED reports the new DPI in wParam before GetDpiForWindow is
// guaranteed to reflect the new monitor. The value is cached per window so the
// window procedure, minimum-size calculation and next-frame rescale all use the
// same DPI.
// Supports two distinct windows.
struct CachedWindowDpi
{
    HWND hwnd[2]{nullptr, nullptr};
    UINT dpi[2]{0, 0};
};

inline CachedWindowDpi& cachedWindowDpi()
{
    static CachedWindowDpi state{};
    return state;
}

} // namespace detail

// Records the DPI reported by WM_DPICHANGED for a given HWND.
// Caches the value so the window, ImGui scaling and geometry calculations
// use a consistent value. Supports two distinct windows.
inline void setWindowDpi(HWND hwnd, UINT dpi)
{
    if (hwnd == nullptr || dpi == 0) {
        return;
    }
    detail::CachedWindowDpi& state = detail::cachedWindowDpi();
    // Update existing entry or add to first empty slot
    for (int i = 0; i < 2; i++) {
        if (state.hwnd[i] == hwnd) {
            state.dpi[i] = dpi;
            return;
        }
        if (state.hwnd[i] == nullptr) {
            state.hwnd[i] = hwnd;
            state.dpi[i] = dpi;
            return;
        }
    }
}

// Drops the cached value when the window is destroyed.
inline void clearWindowDpi(HWND hwnd)
{
    detail::CachedWindowDpi& state = detail::cachedWindowDpi();
    if (state.hwnd[0] == hwnd) {
        state.hwnd[0] = nullptr;
        state.dpi[0] = 0;
    }
    else if (state.hwnd[1] == hwnd) {
        state.hwnd[1] = nullptr;
        state.dpi[1] = 0;
    }
}

// Returns the DPI of the monitor associated with `hwnd` (96 when unknown).
// GetDpiForWindow is resolved dynamically so the code keeps building and
// running with older SDK headers while using the accurate per-monitor value
// on Windows 10 1607+.
inline UINT getWindowDpi(HWND hwnd)
{
    // Prefer the value reported by WM_DPICHANGED (see setWindowDpi above).
    const detail::CachedWindowDpi& cached = detail::cachedWindowDpi();
    if (hwnd != nullptr) {
        if (cached.hwnd[0] == hwnd && cached.dpi[0] != 0) {
            return cached.dpi[0];
        }
        if (cached.hwnd[1] == hwnd && cached.dpi[1] != 0) {
            return cached.dpi[1];
        }
    }

    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    static const GetDpiForWindowFn getDpiForWindow = [] {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        return user32 != nullptr
            ? reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(user32, "GetDpiForWindow"))
            : nullptr;
    }();

    if (getDpiForWindow != nullptr && hwnd != nullptr) {
        const UINT dpi = getDpiForWindow(hwnd);
        if (dpi != 0) {
            return dpi;
        }
    }

    HDC screen = GetDC(nullptr);
    const UINT dpi = screen != nullptr ? static_cast<UINT>(GetDeviceCaps(screen, LOGPIXELSX)) : 96;
    if (screen != nullptr) {
        ReleaseDC(nullptr, screen);
    }
    return dpi != 0 ? dpi : 96;
}

inline float getWindowDpiScale(HWND hwnd)
{
    return static_cast<float>(getWindowDpi(hwnd)) / 96.0f;
}

} // namespace answered