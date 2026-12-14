#include "pch.h"
#include "core/BackgroundWindowResolver.h"

#include <windows.h>
#include <dwmapi.h>
#include <psapi.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

#include "core/SafeWin32.h"
#include "core/Utf8.h"

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "psapi.lib")

namespace answered {

namespace {

bool rectHasArea(const RECT& rect)
{
    return rect.right > rect.left && rect.bottom > rect.top;
}

std::string processNameForId(uint32_t processId)
{
    if (processId == 0) {
        return {};
    }
    HANDLE process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (process == nullptr) {
        return {};
    }
    wchar_t buffer[MAX_PATH] = L"";
    DWORD size = static_cast<DWORD>(std::size(buffer));
    std::string name;
    if (::QueryFullProcessImageNameW(process, 0, buffer, &size) && size > 0) {
        std::wstring full(buffer, size);
        const size_t slash = full.find_last_of(L"\\/");
        std::wstring base = slash == std::wstring::npos ? full : full.substr(slash + 1);
        name = answered::to_utf8(base);
    }
    ::CloseHandle(process);
    return name;
}

bool isWindowCloaked(HWND hwnd)
{
    if (!win32::isValidWindow(hwnd)) {
        return true;
    }
    DWORD cloaked = 0;
    const HRESULT hr = ::DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    return SUCCEEDED(hr) && cloaked != 0;
}

struct EnumerationContext
{
    uint32_t ownProcessId{0};
    HWND extraExclude{nullptr};
    std::vector<ExternalWindowInfo>* out{nullptr};
};

BOOL CALLBACK enumTopLevelWindow(HWND hwnd, LPARAM param)
{
    auto* context = reinterpret_cast<EnumerationContext*>(param);
    if (context == nullptr || context->out == nullptr || hwnd == context->extraExclude) {
        return TRUE;
    }
    if (!win32::isValidWindow(hwnd)) {
        return TRUE;
    }

    DWORD processId = 0;
    win32::getWindowThreadProcessId(hwnd, &processId);

    WindowEligibility eligibility;
    eligibility.hasHandle = true;
    eligibility.visible = ::IsWindowVisible(hwnd) != FALSE;
    eligibility.minimized = ::IsIconic(hwnd) != FALSE;
    eligibility.cloaked = isWindowCloaked(hwnd);
    const LONG_PTR exStyle = win32::getWindowLongPtr(hwnd, GWL_EXSTYLE);
    eligibility.toolWindow = (exStyle & WS_EX_TOOLWINDOW) != 0;
    eligibility.ownedWithoutAppWindow =
        ::GetWindow(hwnd, GW_OWNER) != nullptr && (exStyle & WS_EX_APPWINDOW) == 0;
    eligibility.hasTitle = !win32::getWindowText(hwnd).empty();
    eligibility.processId = processId;

    RECT bounds{};
    if (win32::getWindowRect(hwnd, &bounds)) {
        eligibility.width = bounds.right - bounds.left;
        eligibility.height = bounds.bottom - bounds.top;
    }

    if (!isEligibleExternalWindow(eligibility, context->ownProcessId)) {
        return TRUE;
    }

    ExternalWindowInfo info;
    info.handle = hwnd;
    info.title = answered::to_utf8(win32::getWindowText(hwnd));
    info.processId = processId;
    info.processName = processNameForId(processId);
    resolveWindowBounds(hwnd, &info.bounds, &info.error);
    info.width = info.bounds.right - info.bounds.left;
    info.height = info.bounds.bottom - info.bounds.top;
    info.visible = eligibility.visible;
    info.minimized = eligibility.minimized;
    info.cloaked = eligibility.cloaked;
    info.valid = rectHasArea(info.bounds) && info.error.empty();
    if (!info.valid) {
        // Never offer a window that cannot produce an image.
        return TRUE;
    }
    context->out->push_back(std::move(info));
    return TRUE;
}

} // namespace

bool isEligibleExternalWindow(const WindowEligibility& input, uint32_t ownProcessId)
{
    if (!input.hasHandle) {
        return false;
    }
    if (input.processId == 0 || input.processId == ownProcessId) {
        return false;
    }
    if (!input.visible || input.minimized || input.cloaked) {
        return false;
    }
    if (input.toolWindow || input.ownedWithoutAppWindow) {
        return false;
    }
    if (!input.hasTitle) {
        return false;
    }
    if (input.width <= 0 || input.height <= 0) {
        return false;
    }
    return true;
}

std::vector<ExternalWindowInfo> enumerateExternalWindows(uint32_t ownProcessId,
                                                         HWND extraExclude)
{
    std::vector<ExternalWindowInfo> windows;
    EnumerationContext context;
    context.ownProcessId = ownProcessId;
    context.extraExclude = extraExclude;
    context.out = &windows;
    ::EnumWindows(enumTopLevelWindow, reinterpret_cast<LPARAM>(&context));

    std::sort(windows.begin(), windows.end(),
              [](const ExternalWindowInfo& a, const ExternalWindowInfo& b) {
                  if (a.processName != b.processName) {
                      return a.processName < b.processName;
                  }
                  return a.title < b.title;
              });
    return windows;
}

bool chooseWindowBounds(const RECT& dwmBounds, bool dwmValid,
                        const RECT& windowBounds, RECT* chosen)
{
    if (chosen == nullptr) {
        return false;
    }
    if (dwmValid && rectHasArea(dwmBounds)) {
        *chosen = dwmBounds;
        return true;
    }
    if (rectHasArea(windowBounds)) {
        *chosen = windowBounds;
        return true;
    }
    return false;
}

bool resolveWindowBounds(HWND hwnd, RECT* bounds, std::string* error)
{
    if (bounds == nullptr) {
        return false;
    }
    if (!win32::isValidWindow(hwnd)) {
        if (error != nullptr) {
            *error = "The window no longer exists.";
        }
        return false;
    }

    RECT dwmBounds{};
    const HRESULT hr = ::DwmGetWindowAttribute(
        hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &dwmBounds, sizeof(dwmBounds));

    RECT windowBounds{};
    const bool haveWindowBounds = win32::getWindowRect(hwnd, &windowBounds);

    RECT result{};
    if (!chooseWindowBounds(dwmBounds, SUCCEEDED(hr), windowBounds, &result)) {
        if (error != nullptr) {
            *error = "The window has no visible area.";
        }
        return false;
    }
    *bounds = result;
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

bool revalidateExternalWindow(const ExternalWindowInfo& stored,
                              ExternalWindowInfo* refreshed,
                              std::string* error)
{
    if (refreshed == nullptr) {
        return false;
    }
    if (!win32::isValidWindow(stored.handle)) {
        if (error != nullptr) {
            *error = "The selected window no longer exists.";
        }
        return false;
    }
    if (::IsIconic(stored.handle)) {
        if (error != nullptr) {
            *error = "The selected window is minimized.";
        }
        return false;
    }

    ExternalWindowInfo current;
    current.handle = stored.handle;
    DWORD processId = 0;
    win32::getWindowThreadProcessId(stored.handle, &processId);
    current.processId = processId;
    current.processName = processNameForId(processId);
    current.title = answered::to_utf8(win32::getWindowText(stored.handle));
    current.visible = ::IsWindowVisible(stored.handle) != FALSE;
    current.minimized = ::IsIconic(stored.handle) != FALSE;
    current.cloaked = isWindowCloaked(stored.handle);
    current.valid = resolveWindowBounds(stored.handle, &current.bounds, &current.error);
    current.width = current.bounds.right - current.bounds.left;
    current.height = current.bounds.bottom - current.bounds.top;

    if (!current.valid) {
        if (error != nullptr) {
            *error = current.error.empty() ? "The selected window cannot be captured."
                                           : current.error;
        }
        return false;
    }
    if (!current.visible) {
        if (error != nullptr) {
            *error = "The selected window is not visible.";
        }
        return false;
    }
    if (current.cloaked) {
        if (error != nullptr) {
            *error = "The selected window is not visible.";
        }
        return false;
    }

    *refreshed = std::move(current);
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

std::string currentProcessName()
{
    return processNameForId(::GetCurrentProcessId());
}

uint32_t currentProcessIdValue()
{
    return static_cast<uint32_t>(::GetCurrentProcessId());
}

std::string processNameForProcessId(uint32_t processId)
{
    return processNameForId(processId);
}

} // namespace answered
