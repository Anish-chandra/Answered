#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace answered {

// A snapshot of one top-level window.
//
// The HWND is only a hint: windows can be destroyed at any time, so callers
// must revalidate with revalidateExternalWindow() immediately before use and
// never dereference a stored handle blindly.
struct ExternalWindowInfo
{
    HWND handle{nullptr};
    std::string title;
    std::string processName;
    uint32_t processId{0};
    RECT bounds{0, 0, 0, 0};
    int width{0};
    int height{0};
    bool visible{false};
    bool minimized{false};
    bool cloaked{false};
    bool valid{false};
    std::string error;
};

// Pure description of a window used by the eligibility rule. Keeping this
// free of HWNDs makes the rule deterministic and testable without a desktop.
struct WindowEligibility
{
    bool hasHandle{true};
    bool visible{true};
    bool minimized{false};
    bool cloaked{false};
    bool toolWindow{false};
    bool ownedWithoutAppWindow{false};
    bool hasTitle{true};
    int width{0};
    int height{0};
    uint32_t processId{0};
};

// True when the window may be offered as an external capture target:
// - belongs to another process than Answered,
// - is visible, not minimized and not DWM-cloaked,
// - is a titled, non-tool, non-owned-dialog window,
// - has a non-zero area.
bool isEligibleExternalWindow(const WindowEligibility& input, uint32_t ownProcessId);

// Enumerates top-level windows in Z-order, excluding every window of the
// Answered process (Dashboard, Assistant, hidden helpers) and `extraExclude`.
std::vector<ExternalWindowInfo> enumerateExternalWindows(uint32_t ownProcessId,
                                                         HWND extraExclude = nullptr);

// Refreshes a stored entry. Returns false (with a short reason) when the
// window no longer exists or is no longer capturable.
bool revalidateExternalWindow(const ExternalWindowInfo& stored,
                              ExternalWindowInfo* refreshed,
                              std::string* error);

// Resolves a window's bounds in physical screen pixels, preferring DWM
// extended frame bounds (which exclude the invisible resize border) and
// falling back to GetWindowRect when they are unavailable or implausible.
bool resolveWindowBounds(HWND hwnd, RECT* bounds, std::string* error);

// Pure selection between a DWM candidate and a classic window rect.
bool chooseWindowBounds(const RECT& dwmBounds, bool dwmValid,
                        const RECT& windowBounds, RECT* chosen);

std::string currentProcessName();
uint32_t currentProcessIdValue();

// Executable file name (no path) of any process id, "" when unavailable.
std::string processNameForProcessId(uint32_t processId);

} // namespace answered
