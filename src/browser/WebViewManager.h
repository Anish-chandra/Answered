#pragma once

#include <windows.h>
#include <webview2.h>
#include <wrl.h>

#include <memory>
#include <string>
#include <utility>

namespace answered {

// Owns the WebView2 environment, controller and core WebView for the
// application window. All WebView2 calls are made on the UI thread.
//
// The controller is created asynchronously. Until getState() reports Ready
// the browser methods are no-ops (navigation failures are reported through
// getLastError()).
class WebViewManager
{
public:
    enum class State {
        NotInitialized,
        Initializing,
        Ready,
        Failed
    };

    WebViewManager();
    ~WebViewManager();

    WebViewManager(const WebViewManager&) = delete;
    WebViewManager& operator=(const WebViewManager&) = delete;

    // Starts asynchronous environment/controller creation. Safe to call more
    // than once; returns false if initialization cannot be started, in which
    // case getLastError() explains why.
    bool initialize(HWND parentWnd);

    // Releases event handlers, closes the controller and drops all COM
    // references. Safe to call at any time, including before initialize().
    void shutdown();

    // Position/size of the WebView2 child window inside the parent window
    // client area, in physical pixels.
    void setBounds(int x, int y, int width, int height);
    void setVisible(bool visible);

    // Optional distinct user-data folder. Two WebView2 environments in one
    // process must not share a user data folder; the Assistant browser uses a
    // suffix so it cannot conflict with the Dashboard browser. Must be called
    // before initialize().
    void setUserDataFolderSuffix(std::wstring suffix)
    {
        m_userDataFolderSuffix = std::move(suffix);
    }

    // Navigates to an http:// or https:// URL (a bare host name is upgraded
    // to https://). Returns false and sets getLastError() for invalid input
    // or when the browser is not ready.
    bool navigate(const std::wstring& url);

    void goBack();
    void goForward();
    void reload();
    void stop();

    bool isInitialized() const { return m_state == State::Ready && m_webView != nullptr; }
    bool canGoBack() const { return m_canGoBack; }
    bool canGoForward() const { return m_canGoForward; }
    bool isLoading() const { return m_isLoading; }

    State getState() const { return m_state; }
    std::wstring getCurrentURL() const { return m_currentUrl; }
    std::wstring getStatusMessage() const;
    std::wstring getLastError() const { return m_lastError; }
    std::wstring getRuntimeVersion() const { return m_runtimeVersion; }
    void clearError() { m_lastError.clear(); }

private:
    // Shared with asynchronous callbacks so a late callback can detect that
    // the manager was shut down and return without touching it.
    struct CallbackState;

    bool createEnvironment();
    void handleEnvironmentCreated(HRESULT errorCode, ICoreWebView2Environment* environment);
    void handleControllerCreated(HRESULT errorCode, ICoreWebView2Controller* controller);
    void registerEventHandlers();
    void removeEventHandlers();

    void applyBounds();
    void applyVisibility();
    void updateSource();
    void updateHistoryState();
    void setFailure(const std::wstring& message, HRESULT errorCode = S_OK);

    void onNavigationStarting(ICoreWebView2NavigationStartingEventArgs* args);
    void onNavigationCompleted(ICoreWebView2NavigationCompletedEventArgs* args);
    void onSourceChanged();
    void onHistoryChanged();
    void onNewWindowRequested(ICoreWebView2NewWindowRequestedEventArgs* args);
    void capturePreviewForDiagnostics();

    HWND m_parentWnd{nullptr};

    Microsoft::WRL::ComPtr<ICoreWebView2Environment> m_environment;
    Microsoft::WRL::ComPtr<ICoreWebView2Controller> m_controller;
    Microsoft::WRL::ComPtr<ICoreWebView2> m_webView;

    Microsoft::WRL::ComPtr<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler> m_environmentHandler;
    Microsoft::WRL::ComPtr<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler> m_controllerHandler;
    Microsoft::WRL::ComPtr<ICoreWebView2NavigationStartingEventHandler> m_navigationStartingHandler;
    Microsoft::WRL::ComPtr<ICoreWebView2NavigationCompletedEventHandler> m_navigationCompletedHandler;
    Microsoft::WRL::ComPtr<ICoreWebView2SourceChangedEventHandler> m_sourceChangedHandler;
    Microsoft::WRL::ComPtr<ICoreWebView2HistoryChangedEventHandler> m_historyChangedHandler;
    Microsoft::WRL::ComPtr<ICoreWebView2NewWindowRequestedEventHandler> m_newWindowRequestedHandler;

    EventRegistrationToken m_navigationStartingToken{};
    EventRegistrationToken m_navigationCompletedToken{};
    EventRegistrationToken m_sourceChangedToken{};
    EventRegistrationToken m_historyChangedToken{};
    EventRegistrationToken m_newWindowRequestedToken{};

    std::shared_ptr<CallbackState> m_callbackState;

    State m_state{State::NotInitialized};
    bool m_isLoading{false};
    bool m_canGoBack{false};
    bool m_canGoForward{false};

    bool m_visible{false};
    bool m_appliedVisible{false};
    bool m_appliedVisibleValid{false};

    bool m_hasBounds{false};
    RECT m_bounds{};
    RECT m_appliedBounds{};
    bool m_appliedBoundsValid{false};

    bool m_previewCapturedForNavigation{false};

    std::wstring m_currentUrl;
    std::wstring m_navigationUrl;
    std::wstring m_lastError;
    std::wstring m_runtimeVersion;
    std::wstring m_userDataFolder;
    std::wstring m_userDataFolderSuffix;
    std::wstring m_browserExecutableFolder;
    bool m_stopRequested{false};
};

} // namespace answered
