#include "pch.h"
#include "core/Application.h"

#include <objbase.h>

#include "core/Dpi.h"
#include "core/HotkeyManager.h"

// State for minimize-to-tray window restoration.
// Captured before the window is hidden, used when restoring from the system tray.
int g_trayRestoreShowCmd = SW_SHOWNORMAL;

// Main window handle (set in Application::initialize).
HWND g_mainWindowHandle{nullptr};

// Assistant window handle (created in Application::initialize).
HWND g_assistantWindow{nullptr};

// ImGui contexts, one per top-level window. The window procedure selects the
// matching context so each window processes its own input independently.
ImGuiContext* g_dashboardImGuiContext{nullptr};
ImGuiContext* g_assistantImGuiContext{nullptr};

// Forward declaration required by the Win32 backend (see imgui_impl_win32.h)
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

// Shared window helpers for hotkey and tray actions. Both windows are plain
// top-level HWNDs, so the same logic serves the Dashboard and the Assistant.
void showAndFocus(HWND hwnd)
{
    if (hwnd == nullptr || !::IsWindow(hwnd)) {
        return;
    }
    if (::IsIconic(hwnd)) {
        ::ShowWindow(hwnd, SW_RESTORE);
    } else {
        ::ShowWindow(hwnd, SW_SHOW);
    }
    ::SetForegroundWindow(hwnd);
    ::SetFocus(hwnd);
}

void hideWindow(HWND hwnd)
{
    if (hwnd != nullptr && ::IsWindow(hwnd)) {
        ::ShowWindow(hwnd, SW_HIDE);
    }
}

void toggleWindowVisibility(HWND hwnd)
{
    if (hwnd == nullptr || !::IsWindow(hwnd)) {
        return;
    }
    if (::IsWindowVisible(hwnd) && !::IsIconic(hwnd)) {
        hideWindow(hwnd);
    } else {
        showAndFocus(hwnd);
    }
}

} // namespace

// Window procedure
// Routes messages for both the main window and the assistant window based on hwnd.
LRESULT CALLBACK WndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    // Global shortcuts (dispatch and rebinding capture) are owned by
    // HotkeyManager; only its window receives them.
    if (answered::HotkeyManager::get().handleWindowMessage(hwnd, uMsg, wParam, lParam)) {
        return 0;
    }

    // Route input to the ImGui context that owns the receiving HWND. Each
    // window has its own context/backend data, so the handler must see the
    // matching current context.
    //
    // The previous context is restored afterwards. Message dispatch can happen
    // synchronously in the middle of an ImGui frame (SetForegroundWindow, file
    // dialogs, PrintWindow into another process), and leaking a context switch
    // there made later SameLine()/EndPopup() calls run against the other
    // context with no current window - the crash confirmed by the minidumps.
    ImGuiContext* targetContext = nullptr;
    if (hwnd == g_assistantWindow) {
        targetContext = g_assistantImGuiContext;
    } else if (hwnd == g_mainWindowHandle) {
        targetContext = g_dashboardImGuiContext;
    }
    if (targetContext != nullptr) {
        ImGuiContext* previousContext = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(targetContext);
        const bool handled =
            ImGui_ImplWin32_WndProcHandler(hwnd, uMsg, wParam, lParam) != 0;
        ImGui::SetCurrentContext(previousContext);
        if (handled) {
            return 1;
        }
    }

    switch (uMsg) {
    case WM_CLOSE: {
        // The assistant simply hides; the main window honours close-to-tray.
        if (hwnd == g_assistantWindow) {
            ::ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        if (answered::ConfigManager::get().getCloseToTray()) {
            ::ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        ::DestroyWindow(hwnd);
        return 0;
    }
    case WM_DESTROY:
        if (hwnd == g_assistantWindow) {
            g_assistantWindow = nullptr;
        } else if (hwnd == g_mainWindowHandle) {
            g_mainWindowHandle = nullptr;
            PostQuitMessage(0);
        }
        return 0;
    case WM_SIZE: {
        // Handle window resize for the affected window
        if (wParam == SIZE_MINIMIZED) {
            // Minimize-to-tray is a Dashboard preference; the Assistant keeps
            // normal minimize/restore behavior.
            if (hwnd == g_mainWindowHandle && answered::ConfigManager::get().getMinimizeToTray()) {
                // Capture the window's current show state before hiding
                WINDOWPLACEMENT placement{};
                placement.length = sizeof(placement);
                GetWindowPlacement(hwnd, &placement);
                g_trayRestoreShowCmd = placement.showCmd;
                // Hide the window; the tray icon restores it.
                ::ShowWindow(hwnd, SW_HIDE);
            }
        }
        // Swap chains are kept in sync by Application::run each frame.
        break;
    }
    case WM_HOTKEY:
        // Dispatched by HotkeyManager (single registration authority). If it
        // did not consume the message, fall through.
        break;
    case WM_DPICHANGED: {
        // wParam contains the new DPI value reported by Windows
        // Cache it for the appropriate window
        if (hwnd != nullptr) {
            answered::setWindowDpi(hwnd, static_cast<UINT>(wParam));
        }
        break;
    }
    case WM_APP + 0x11D: {
        // Tray icon notification message (callback message set in
        // TrayIcon::m_nid.uCallbackMessage).
        UINT msg = LOWORD(lParam);
        if (msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK) {
            // Left-click or double-click on tray icon: restore the Dashboard.
            showAndFocus(g_mainWindowHandle);
        }
        else if (msg == WM_RBUTTONUP) {
            // Right-click on tray icon: show context menu
            HMENU hMenu = CreatePopupMenu();
            if (hMenu) {
                AppendMenuW(hMenu, MF_STRING, (UINT)1001, L"Restore &Dashboard");
                AppendMenuW(hMenu, MF_STRING, (UINT)1004, L"Restore &Assistant");
                AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(hMenu, MF_STRING, (UINT)1005, L"Show / Hide &Assistant");
                AppendMenuW(hMenu, MF_STRING, (UINT)1006, L"Show / Hide D&ashboard");
                AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(hMenu, MF_STRING, (UINT)1002, L"E&xit Answered");
                POINT pt;
                GetCursorPos(&pt);
                // Revalidate: the Dashboard may have been destroyed while the
                // tray icon still exists.
                HWND menuOwner = (g_mainWindowHandle != nullptr &&
                                  ::IsWindow(g_mainWindowHandle))
                    ? g_mainWindowHandle : nullptr;
                // Required so the menu closes correctly when clicking elsewhere.
                if (menuOwner != nullptr) {
                    ::SetForegroundWindow(menuOwner);
                }
                UINT cmd = TrackPopupMenu(hMenu,
                    TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, menuOwner, nullptr);
                if (menuOwner != nullptr) {
                    ::PostMessageW(menuOwner, WM_NULL, 0, 0);
                }
                if (cmd && menuOwner != nullptr) {
                    SendMessageW(menuOwner, WM_COMMAND, cmd, 0);
                }
                DestroyMenu(hMenu);
            }
        }
        break;
    }

    case WM_COMMAND: {
        int wmId = LOWORD(wParam);
        switch (wmId) {
        case 1001: // Restore Dashboard
            showAndFocus(g_mainWindowHandle);
            break;
        case 1002: // Exit
            ::PostQuitMessage(0);
            break;
        case 1004: // Restore Assistant
            showAndFocus(g_assistantWindow);
            break;
        case 1005: // Show / Hide Assistant
            toggleWindowVisibility(g_assistantWindow);
            break;
        case 1006: // Show / Hide Dashboard
            toggleWindowVisibility(g_mainWindowHandle);
            break;
        default:
            break;
        }
        break;
    }

    default:
        // Use the wide variant explicitly: the project does not define
        // UNICODE, so the DefWindowProc macro would resolve to the ANSI
        // version and truncate wide window titles at the first NUL byte.
        return ::DefWindowProcW(hwnd, uMsg, wParam, lParam);
    }
    return 0;
}

// Entry point for Windows application
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine, int nCmdShow)
{
    UNREFERENCED_PARAMETER(hPrevInstance);
    UNREFERENCED_PARAMETER(lpCmdLine);

    // WebView2 requires the UI thread to be a single-threaded apartment.
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // Create and run the application
    answered::Application app(hInstance, nCmdShow);
    const int result = app.run();

    if (SUCCEEDED(comResult)) {
        CoUninitialize();
    }

    return result;
}