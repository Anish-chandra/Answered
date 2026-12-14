#pragma once

#include <windows.h>

#include <array>
#include <chrono>
#include <functional>
#include <string>

namespace answered {

// Manages global hotkeys registered with RegisterHotKey on the main window.
// The stable IDs are the Action enum values, so bindings survive restarts.
class HotkeyManager
{
public:
    enum class Action : int {
        ToggleWindow = 1,
        ToggleAssistant = 2,
        OpenAsk = 3,
        OpenBrowser = 4,
        OpenInterview = 5,
        TakeScreenshot = 6,
        ScreenInspect = 7,
        NewConversation = 8,
        StopGeneration = 9,
        ToggleInterviewSession = 10,
        AnswerLastQuestion = 11,
        ToggleAudioListening = 12,
        Quit = 13
    };

    static constexpr int kActionCount = 13;

    struct Binding {
        int virtualKey{0};
        int modifiers{0};
        bool enabled{true};
    };

    struct Status {
        bool registered{false};
        std::string message;
    };

    // Application-level actions that are not owned by the hotkey manager
    // itself (window toggles / quit are handled internally).
    using ActionHandler = std::function<void(Action)>;

    static HotkeyManager& get();

    void initialize(HWND hwnd);
    void shutdown();

    // Routes WM_HOTKEY and rebinding key events. Returns true when consumed.
    bool handleWindowMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void setActionHandler(ActionHandler handler);

    Binding getBinding(Action action) const;
    Status getStatus(Action action) const;
    bool isRegistered(Action action) const;

    void setEnabled(Action action, bool enabled);
    bool rebind(Action action, int virtualKey, int modifiers, std::string& error);
    bool resetToDefault(Action action, std::string& error);
    void resetAllToDefaults();

    // Rebind capture. The next modifier + key combination is captured from the
    // window procedure; the UI just polls isCapturing() and never blocks.
    void beginCapture(Action action);
    void cancelCapture();
    bool isCapturing() const { return m_capturing; }
    Action getCaptureAction() const { return m_captureAction; }
    const std::string& getCaptureError() const { return m_captureError; }

    static bool isActionAvailable(Action action);
    static const char* actionName(Action action);
    static const char* actionConfigKey(Action action);
    static const char* actionUnavailableReason(Action action);
    static std::string formatShortcut(int virtualKey, int modifiers);
    static std::string keyName(int virtualKey);

    // Short-lived notice shown by the UI (e.g. unavailable action).
    bool getActiveNotice(std::string& text) const;

    // Placement snapshot captured just before the show/hide hotkey hid the
    // window. Used by geometry persistence so quitting while hidden still
    // stores the correct normal rectangle and maximized flag.
    bool getHiddenPlacement(WINDOWPLACEMENT& placement) const;

private:
    HotkeyManager() = default;
    ~HotkeyManager() = default;
    HotkeyManager(const HotkeyManager&) = delete;
    HotkeyManager& operator=(const HotkeyManager&) = delete;

    static int actionIndex(Action action) { return static_cast<int>(action) - 1; }
    static int actionId(Action action) { return static_cast<int>(action); }

    Binding defaultBinding(Action action) const;
    void loadBindings();
    void persistBinding(Action action);
    void registerAction(Action action);
    void unregisterAction(Action action);
    void dispatch(Action action);
    void toggleWindowVisibility();
    void setStatus(Action action, bool registered, const std::string& message);
    void processCaptureKey(UINT vk, bool down);
    void postNotice(const std::string& text);

    HWND m_hwnd{nullptr};
    bool m_initialized{false};
    std::array<Binding, kActionCount> m_bindings{};
    std::array<Status, kActionCount> m_status{};
    std::array<bool, kActionCount> m_registered{};

    bool m_capturing{false};
    Action m_captureAction{Action::ToggleWindow};
    bool m_captureCtrl{false};
    bool m_captureShift{false};
    bool m_captureAlt{false};
    bool m_captureWin{false};
    std::string m_captureError;

    std::string m_notice;
    std::chrono::steady_clock::time_point m_noticeTime{};

    ActionHandler m_actionHandler;

    // The show/hide hotkey stores the placement captured immediately before
    // hiding so maximize/restore state is not inferred from stale window
    // state. Normal windows and maximized windows both round-trip exactly.
    bool m_hiddenByHotkey{false};
    bool m_hiddenPlacementValid{false};
    WINDOWPLACEMENT m_hiddenPlacement{};
};

} // namespace answered
