#include "pch.h"
#include "HotkeyManager.h"

#include <string>

#include "ConfigManager.h"
#include "HotkeyBinding.h"
#include "Logger.h"
#include "WindowGeometry.h"
#include "core/Utf8.h"

namespace answered {

namespace {

constexpr int kModifierMask = MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN;

bool isModifierKey(UINT vk)
{
    switch (vk) {
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_SHIFT:   case VK_LSHIFT:   case VK_RSHIFT:
    case VK_MENU:    case VK_LMENU:    case VK_RMENU:
    case VK_LWIN:    case VK_RWIN:
        return true;
    default:
        return false;
    }
}

} // namespace

HotkeyManager& HotkeyManager::get()
{
    static HotkeyManager instance;
    return instance;
}

HotkeyManager::Binding HotkeyManager::defaultBinding(Action action) const
{
    switch (action) {
    case Action::ToggleWindow:          return { VK_SPACE, MOD_CONTROL | MOD_ALT, true };
    case Action::ToggleAssistant:       return { 'A', MOD_CONTROL | MOD_ALT, true };
    case Action::OpenAsk:               return { '1', MOD_CONTROL | MOD_ALT, true };
    case Action::OpenBrowser:           return { '2', MOD_CONTROL | MOD_ALT, true };
    case Action::OpenInterview:         return { '3', MOD_CONTROL | MOD_ALT, true };
    case Action::TakeScreenshot:        return { 'S', MOD_CONTROL | MOD_SHIFT, true };
    case Action::ScreenInspect:         return { 'I', MOD_CONTROL | MOD_SHIFT, true };
    case Action::NewConversation:       return { 'N', MOD_CONTROL | MOD_ALT, true };
    case Action::StopGeneration:        return { 'X', MOD_CONTROL | MOD_ALT, true };
    case Action::ToggleInterviewSession:return { 'R', MOD_CONTROL | MOD_ALT, true };
    case Action::AnswerLastQuestion:    return { VK_RETURN, MOD_CONTROL | MOD_ALT, true };
    case Action::ToggleAudioListening:  return { 'L', MOD_CONTROL | MOD_SHIFT, true };
    case Action::Quit:                  return { 'Q', MOD_CONTROL | MOD_ALT, true };
    }
    return {};
}

const char* HotkeyManager::actionName(Action action)
{
    switch (action) {
    case Action::ToggleWindow:          return "Show / Hide Dashboard";
    case Action::ToggleAssistant:       return "Show / Hide Assistant";
    case Action::OpenAsk:               return "Open Assistant: Ask";
    case Action::OpenBrowser:           return "Open Assistant: Browser";
    case Action::OpenInterview:         return "Open Assistant: Interview Mode";
    case Action::TakeScreenshot:        return "Start Snip";
    case Action::ScreenInspect:         return "Start Screen Inspect";
    case Action::NewConversation:       return "New Conversation";
    case Action::StopGeneration:        return "Stop AI Generation";
    case Action::ToggleInterviewSession:return "Start / Pause Interview Session";
    case Action::AnswerLastQuestion:    return "Answer Last Question";
    case Action::ToggleAudioListening:  return "Start / Stop Audio Listening";
    case Action::Quit:                  return "Quit Answered";
    }
    return "Unknown";
}

const char* HotkeyManager::actionConfigKey(Action action)
{
    switch (action) {
    case Action::ToggleWindow:          return "toggle_window";
    case Action::ToggleAssistant:       return "toggle_assistant";
    case Action::OpenAsk:               return "open_ask";
    case Action::OpenBrowser:           return "open_browser";
    case Action::OpenInterview:         return "open_interview";
    case Action::TakeScreenshot:        return "take_screenshot";
    case Action::ScreenInspect:         return "screen_inspect";
    case Action::NewConversation:       return "new_conversation";
    case Action::StopGeneration:        return "stop_generation";
    case Action::ToggleInterviewSession:return "toggle_interview_session";
    case Action::AnswerLastQuestion:    return "answer_last_question";
    case Action::ToggleAudioListening:  return "toggle_audio_listening";
    case Action::Quit:                  return "quit";
    }
    return "unknown";
}

bool HotkeyManager::isActionAvailable(Action action)
{
    (void)action;
    // Every bound action is implemented by the current application.
    return true;
}

const char* HotkeyManager::actionUnavailableReason(Action action)
{
    (void)action;
    return "";
}

void HotkeyManager::initialize(HWND hwnd)
{
    if (m_initialized) {
        return;
    }
    m_hwnd = hwnd;
    m_initialized = true;
    loadBindings();

    for (int i = 0; i < kActionCount; ++i) {
        const Action action = static_cast<Action>(i + 1);

        if (!isActionAvailable(action)) {
            setStatus(action, false, std::string("Unavailable - ") + actionUnavailableReason(action));
            Logger::get().info(std::string("Hotkey not registered: ") + actionName(action) +
                " (feature unavailable)");
            continue;
        }

        if (!m_bindings[i].enabled) {
            setStatus(action, false, "Disabled");
            continue;
        }
        registerAction(action);
    }
}

void HotkeyManager::shutdown()
{
    if (!m_initialized) {
        return;
    }

    for (int i = 0; i < kActionCount; ++i) {
        if (m_registered[i]) {
            unregisterAction(static_cast<Action>(i + 1));
        }
    }

    m_capturing = false;
    m_hwnd = nullptr;
    m_initialized = false;
}

std::wstring hotkeySettingKey(const char* actionKey, const wchar_t* field)
{
    return std::wstring(L"hotkey.") + answered::from_utf8(actionKey) + L"." + field;
}

void HotkeyManager::loadBindings()
{
    ConfigManager& config = ConfigManager::get();
    for (int i = 0; i < kActionCount; ++i) {
        const Action action = static_cast<Action>(i + 1);
        const Binding fallback = defaultBinding(action);
        const char* actionKey = actionConfigKey(action);

        const std::wstring vkKey = hotkeySettingKey(actionKey, L"vk");
        if (config.hasSetting(vkKey)) {
            const int virtualKey =
                _wtoi(config.getSetting(vkKey, L"0").c_str());
            const int modifiers = _wtoi(
                config.getSetting(hotkeySettingKey(actionKey, L"mods"), L"0").c_str());
            const bool enabled =
                config.getSetting(hotkeySettingKey(actionKey, L"enabled"), L"1") == L"1";
            if (virtualKey >= 1 && virtualKey <= 255) {
                m_bindings[i].virtualKey = virtualKey;
                m_bindings[i].modifiers = modifiers & kModifierMask;
                m_bindings[i].enabled = enabled;
                continue;
            }
        }
        // Missing or invalid entry: keep the documented default and write it
        // back so the configuration stays explicit.
        m_bindings[i] = fallback;
        persistBinding(action);
    }
}

void HotkeyManager::persistBinding(Action action)
{
    const int index = actionIndex(action);
    const char* actionKey = actionConfigKey(action);
    ConfigManager& config = ConfigManager::get();
    config.setSetting(hotkeySettingKey(actionKey, L"vk"),
                      std::to_wstring(m_bindings[index].virtualKey));
    config.setSetting(hotkeySettingKey(actionKey, L"mods"),
                      std::to_wstring(m_bindings[index].modifiers));
    config.setSetting(hotkeySettingKey(actionKey, L"enabled"),
                      m_bindings[index].enabled ? L"1" : L"0");
}

void HotkeyManager::registerAction(Action action)
{
    const int index = actionIndex(action);
    if (!m_hwnd || !m_bindings[index].enabled || m_bindings[index].virtualKey == 0) {
        return;
    }
    if (m_registered[index]) {
        unregisterAction(action);
    }

    const int modifiers = m_bindings[index].modifiers & kModifierMask;
    if (RegisterHotKey(m_hwnd, actionId(action), modifiers | MOD_NOREPEAT, m_bindings[index].virtualKey)) {
        m_registered[index] = true;
        setStatus(action, true, "Registered");
        Logger::get().info(std::string("Hotkey registered: ") + actionName(action) + " = " +
            formatShortcut(m_bindings[index].virtualKey, modifiers));
        return;
    }

    const DWORD error = GetLastError();
    std::string message;
    if (error == ERROR_HOTKEY_ALREADY_REGISTERED) {
        message = "In use by Windows or another application";
    } else {
        message = "Registration failed (error " + std::to_string(error) + ")";
    }
    setStatus(action, false, message);
    Logger::get().warn(std::string("Hotkey registration failed for ") + actionName(action) + " (" +
        formatShortcut(m_bindings[index].virtualKey, modifiers) + "): " + message);
}

void HotkeyManager::unregisterAction(Action action)
{
    const int index = actionIndex(action);
    if (m_hwnd && m_registered[index]) {
        if (UnregisterHotKey(m_hwnd, actionId(action))) {
            Logger::get().info(std::string("Hotkey unregistered: ") + actionName(action));
        } else {
            Logger::get().warn(std::string("UnregisterHotKey failed for ") + actionName(action) +
                " (error " + std::to_string(GetLastError()) + ")");
        }
    }
    m_registered[index] = false;
    setStatus(action, false, "Not registered");
}

void HotkeyManager::setEnabled(Action action, bool enabled)
{
    const int index = actionIndex(action);
    if (m_bindings[index].enabled == enabled) {
        return;
    }
    m_bindings[index].enabled = enabled;
    persistBinding(action);

    if (enabled && isActionAvailable(action)) {
        registerAction(action);
    } else {
        unregisterAction(action);
        if (!enabled) {
            setStatus(action, false, "Disabled");
        }
    }
}

bool HotkeyManager::rebind(Action action, int virtualKey, int modifiers, std::string& error)
{
    error.clear();
    const int index = actionIndex(action);

    if (!m_hwnd) {
        error = "The main window is not available.";
        return false;
    }
    if (!isActionAvailable(action)) {
        error = std::string(actionName(action)) + " is unavailable. " + actionUnavailableReason(action);
        return false;
    }
    modifiers &= kModifierMask;
    if (!hotkeys::isValidCombination(virtualKey, modifiers, &error)) {
        return false;
    }

    // Reject a combination already assigned to another enabled action.
    std::vector<hotkeys::AssignedCombination> assigned;
    assigned.reserve(kActionCount);
    for (int i = 0; i < kActionCount; ++i) {
        assigned.push_back(hotkeys::AssignedCombination{
            i + 1,
            hotkeys::Combination{ m_bindings[i].virtualKey,
                                  m_bindings[i].modifiers & kModifierMask },
            m_bindings[i].enabled });
    }
    const int duplicate = hotkeys::findDuplicate(
        assigned, static_cast<int>(action),
        hotkeys::Combination{ virtualKey, modifiers });
    if (duplicate != 0) {
        error = std::string("Already assigned to ") +
            actionName(static_cast<Action>(duplicate)) + ".";
        return false;
    }

    const Binding previous = m_bindings[index];
    // Unregister the previous binding before attempting the new one so the
    // same combination can be reassigned and no stale registration remains.
    unregisterAction(action);

    if (RegisterHotKey(m_hwnd, actionId(action), modifiers | MOD_NOREPEAT, virtualKey)) {
        m_registered[index] = true;
        m_bindings[index].virtualKey = virtualKey;
        m_bindings[index].modifiers = modifiers;
        m_bindings[index].enabled = true;
        setStatus(action, true, "Registered");
        persistBinding(action);
        Logger::get().info(std::string("Hotkey rebound: ") + actionName(action) + " = " +
            formatShortcut(virtualKey, modifiers));
        return true;
    }

    const DWORD registrationError = GetLastError();
    // Keep the previous working shortcut.
    m_bindings[index] = previous;
    registerAction(action);

    if (registrationError == ERROR_HOTKEY_ALREADY_REGISTERED) {
        error = "This shortcut is already in use by Windows or another application.";
    } else {
        error = "RegisterHotKey failed (error " + std::to_string(registrationError) + ").";
    }
    Logger::get().warn(std::string("Hotkey rebind failed for ") + actionName(action) + " (" +
        formatShortcut(virtualKey, modifiers) + "): " + error);
    return false;
}

bool HotkeyManager::resetToDefault(Action action, std::string& error)
{
    error.clear();
    const Binding fallback = defaultBinding(action);
    const int index = actionIndex(action);
    for (int i = 0; i < kActionCount; ++i) {
        if (i == index) {
            continue;
        }
        if (m_bindings[i].enabled && m_bindings[i].virtualKey == fallback.virtualKey &&
            (m_bindings[i].modifiers & kModifierMask) ==
                (fallback.modifiers & kModifierMask)) {
            error = std::string("The default shortcut conflicts with ") +
                actionName(static_cast<Action>(i + 1)) + ".";
            return false;
        }
    }
    unregisterAction(action);
    m_bindings[index] = fallback;
    persistBinding(action);
    registerAction(action);
    return true;
}

void HotkeyManager::resetAllToDefaults()
{
    for (int i = 0; i < kActionCount; ++i) {
        if (m_registered[i]) {
            unregisterAction(static_cast<Action>(i + 1));
        }
    }
    for (int i = 0; i < kActionCount; ++i) {
        const Action action = static_cast<Action>(i + 1);
        m_bindings[i] = defaultBinding(action);
        persistBinding(action);
        registerAction(action);
    }
}

bool HotkeyManager::handleWindowMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    (void)lParam;

    // Only the window that owns the registrations may dispatch them.
    if (m_hwnd == nullptr || hwnd != m_hwnd) {
        return false;
    }

    if (msg == WM_HOTKEY) {
        if (m_capturing) {
            // While the user is rebinding, a registered global hotkey would
            // otherwise fire its action (Alt+Space would hide the window).
            // Swallow it instead; Escape still cancels the capture.
            Logger::get().info("Hotkey press ignored while rebinding");
            return true;
        }
        dispatch(static_cast<Action>(static_cast<int>(wParam)));
        return true;
    }

    if (m_capturing &&
        (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP)) {
        const bool down = (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN);
        processCaptureKey(static_cast<UINT>(wParam), down);
        return true;
    }
    return false;
}

void HotkeyManager::dispatch(Action action)
{
    const int index = actionIndex(action);
    if (index < 0 || index >= kActionCount) {
        return;
    }
    if (!m_registered[index] || !m_bindings[index].enabled) {
        Logger::get().warn(std::string("Ignoring hotkey for inactive action: ") + actionName(action));
        return;
    }

    switch (action) {
    case Action::ToggleWindow:
        toggleWindowVisibility();
        break;
    case Action::Quit:
        Logger::get().info("Hotkey requested application quit");
        PostQuitMessage(0);
        break;
    default:
        if (m_actionHandler) {
            m_actionHandler(action);
        } else {
            const std::string message = std::string(actionName(action)) +
                " has no handler in this context.";
            postNotice(message);
            Logger::get().warn(message);
        }
        break;
    }
}

void HotkeyManager::setActionHandler(ActionHandler handler)
{
    m_actionHandler = std::move(handler);
}

bool HotkeyManager::getHiddenPlacement(WINDOWPLACEMENT& placement) const
{
    if (!m_hiddenByHotkey || !m_hiddenPlacementValid) {
        return false;
    }
    placement = m_hiddenPlacement;
    return true;
}

void HotkeyManager::toggleWindowVisibility()
{
    if (!m_hwnd) {
        return;
    }

    if (IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd)) {
        // Capture the exact placement (normal or maximized) before hiding.
        // Saving this instead of relying on IsIconic after SW_HIDE makes the
        // maximize -> hide -> show sequence deterministic.
        WINDOWPLACEMENT placement{};
        placement.length = sizeof(placement);
        m_hiddenPlacementValid = GetWindowPlacement(m_hwnd, &placement) != FALSE;
        if (m_hiddenPlacementValid) {
            m_hiddenPlacement = placement;
        }
        m_hiddenByHotkey = true;
        ShowWindow(m_hwnd, SW_HIDE);
        Logger::get().info("Hotkey: hid the Answered window");
        return;
    }

    if (m_hiddenByHotkey && m_hiddenPlacementValid) {
        // Revalidate the stored normal rectangle in case the monitor topology
        // changed while the window was hidden.
        WINDOWPLACEMENT placement = m_hiddenPlacement;
        const POINT minimum = minimumWindowSize(
            m_hwnd, ConfigManager::get().getSettings().m_uiScale);
        RECT normal = placement.rcNormalPosition;
        normal = normalizeWindowRect(m_hwnd, normal, minimum, false);
        placement.rcNormalPosition = normal;
        if (placement.showCmd == SW_SHOWMINIMIZED || placement.showCmd == SW_SHOWMINNOACTIVE) {
            placement.showCmd = SW_SHOWNORMAL;
        }
        SetWindowPlacement(m_hwnd, &placement);
    } else {
        ShowWindow(m_hwnd, IsIconic(m_hwnd) ? SW_RESTORE : SW_SHOW);
    }

    m_hiddenByHotkey = false;
    m_hiddenPlacementValid = false;
    SetForegroundWindow(m_hwnd);
    // Return keyboard focus to the application so the UI accepts input
    // again after the window is shown.
    SetFocus(m_hwnd);
    Logger::get().info("Hotkey: showed the Answered window");
}

void HotkeyManager::beginCapture(Action action)
{
    m_capturing = true;
    m_captureAction = action;
    m_captureCtrl = false;
    m_captureShift = false;
    m_captureAlt = false;
    m_captureWin = false;
    m_captureError.clear();
}

void HotkeyManager::cancelCapture()
{
    if (!m_capturing) {
        return;
    }
    m_capturing = false;
    m_captureError.clear();
    Logger::get().info("Hotkey rebinding cancelled");
}

void HotkeyManager::processCaptureKey(UINT vk, bool down)
{
    switch (vk) {
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: m_captureCtrl = down; return;
    case VK_SHIFT:   case VK_LSHIFT:   case VK_RSHIFT:   m_captureShift = down; return;
    case VK_MENU:    case VK_LMENU:    case VK_RMENU:    m_captureAlt = down; return;
    case VK_LWIN:    case VK_RWIN:                       m_captureWin = down; return;
    default: break;
    }

    if (!down) {
        return;
    }
    if (vk == VK_ESCAPE) {
        cancelCapture();
        return;
    }
    if (isModifierKey(vk)) {
        return;
    }

    int modifiers = 0;
    if (m_captureCtrl)  modifiers |= MOD_CONTROL;
    if (m_captureShift) modifiers |= MOD_SHIFT;
    if (m_captureAlt)   modifiers |= MOD_ALT;
    if (m_captureWin)   modifiers |= MOD_WIN;

    std::string error;
    if (rebind(m_captureAction, static_cast<int>(vk), modifiers, error)) {
        m_capturing = false;
        m_captureError.clear();
    } else {
        m_captureError = error;
        m_capturing = false;
    }
}

void HotkeyManager::setStatus(Action action, bool registered, const std::string& message)
{
    const int index = actionIndex(action);
    m_status[index].registered = registered;
    m_status[index].message = message;
}

HotkeyManager::Binding HotkeyManager::getBinding(Action action) const
{
    return m_bindings[actionIndex(action)];
}

HotkeyManager::Status HotkeyManager::getStatus(Action action) const
{
    return m_status[actionIndex(action)];
}

bool HotkeyManager::isRegistered(Action action) const
{
    return m_registered[actionIndex(action)];
}

std::string HotkeyManager::formatShortcut(int virtualKey, int modifiers)
{
    return hotkeys::formatShortcut(virtualKey, modifiers);
}

std::string HotkeyManager::keyName(int virtualKey)
{
    return hotkeys::keyName(virtualKey);
}

void HotkeyManager::postNotice(const std::string& text)
{
    m_notice = text;
    m_noticeTime = std::chrono::steady_clock::now();
}

bool HotkeyManager::getActiveNotice(std::string& text) const
{
    if (m_notice.empty()) {
        return false;
    }
    if (std::chrono::steady_clock::now() - m_noticeTime > std::chrono::seconds(4)) {
        return false;
    }
    text = m_notice;
    return true;
}

} // namespace answered
