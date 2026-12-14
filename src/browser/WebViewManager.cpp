#include "pch.h"
#include "browser/WebViewManager.h"

#include <windows.h>
#include <webview2.h>
#include <wrl/implements.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>

#include <objbase.h>

#include "core/Utf8.h"

namespace answered {

struct WebViewManager::CallbackState
{
    // Cleared during shutdown so late asynchronous callbacks do not touch a
    // manager that is going away.
    std::atomic<WebViewManager*> owner{nullptr};
};

namespace {

std::wstring trimWhitespace(const std::wstring& value)
{
    size_t begin = 0;
    while (begin < value.size() && std::iswspace(value[begin]) != 0) {
        ++begin;
    }

    size_t end = value.size();
    while (end > begin && std::iswspace(value[end - 1]) != 0) {
        --end;
    }

    return value.substr(begin, end - begin);
}

std::wstring toLowerAscii(const std::wstring& value)
{
    std::wstring result = value;
    for (wchar_t& c : result) {
        if (c >= L'A' && c <= L'Z') {
            c = static_cast<wchar_t>(c - L'A' + L'a');
        }
    }
    return result;
}

std::wstring hresultHex(HRESULT errorCode)
{
    wchar_t buffer[16]{};
    swprintf_s(buffer, L"0x%08X", static_cast<unsigned int>(errorCode));
    return buffer;
}

// Only http:// and https:// URLs are accepted. A bare host name such as
// "example.com" is upgraded to https://; any other scheme (javascript:,
// file:, data:, ...) is rejected so the address bar can never be used to
// execute arbitrary content.
bool normalizeHttpUrl(const std::wstring& input, std::wstring& normalized, std::wstring& error)
{
    std::wstring url = trimWhitespace(input);
    if (url.empty()) {
        error = L"Enter an address to open.";
        return false;
    }

    for (wchar_t c : url) {
        if (c <= 0x20 || c == 0x7F || c == L'\\') {
            error = L"The address contains spaces or unsupported characters. Encode spaces as %20.";
            return false;
        }
    }

    const size_t colon = url.find(L':');
    const size_t firstDelimiter = url.find_first_of(L"/?#");
    const bool hasScheme = colon != std::wstring::npos &&
        (firstDelimiter == std::wstring::npos || colon < firstDelimiter);

    if (hasScheme) {
        const std::wstring scheme = toLowerAscii(url.substr(0, colon));
        // A dotted token or "localhost" before the colon is a bare host with
        // a port (example.com:8080, localhost:3000, 127.0.0.1:8080), not a
        // custom scheme. Bare bracketed IPv6 literals are handled the same way.
        const bool bareHostWithPort =
            scheme.find(L'.') != std::wstring::npos ||
            scheme == L"localhost" ||
            url.front() == L'[';
        if (bareHostWithPort) {
            url = L"https://" + url;
        } else if (scheme != L"http" && scheme != L"https") {
            error = L"Only http:// and https:// addresses are allowed.";
            return false;
        }
    } else if (url.rfind(L"//", 0) == 0) {
        url = L"https:" + url;
    } else {
        url = L"https://" + url;
    }

    const size_t schemeEnd = url.find(L"://");
    if (schemeEnd == std::wstring::npos) {
        error = L"The address does not contain a valid scheme.";
        return false;
    }

    const size_t authorityStart = schemeEnd + 3;
    size_t authorityEnd = url.find_first_of(L"/?#", authorityStart);
    if (authorityEnd == std::wstring::npos) {
        authorityEnd = url.size();
    }

    std::wstring authority = url.substr(authorityStart, authorityEnd - authorityStart);
    const size_t at = authority.rfind(L'@');
    if (at != std::wstring::npos) {
        authority = authority.substr(at + 1);
    }

    if (authority.empty()) {
        error = L"The address is missing a host name.";
        return false;
    }

    std::wstring host;
    std::wstring port;
    if (authority.front() == L'[') {
        const size_t close = authority.find(L']');
        if (close == std::wstring::npos) {
            error = L"The address contains an invalid IPv6 host.";
            return false;
        }
        host = authority.substr(0, close + 1);
        if (close + 1 < authority.size()) {
            if (authority[close + 1] != L':') {
                error = L"The address contains an invalid host.";
                return false;
            }
            port = authority.substr(close + 2);
        }
    } else {
        const size_t hostPortSeparator = authority.find(L':');
        host = authority.substr(0, hostPortSeparator);
        if (hostPortSeparator != std::wstring::npos) {
            port = authority.substr(hostPortSeparator + 1);
            if (port.empty()) {
                error = L"The address contains an invalid port.";
                return false;
            }
        }
    }

    if (host.empty()) {
        error = L"The address is missing a host name.";
        return false;
    }

    for (wchar_t c : host) {
        const bool allowedAscii = (c >= L'a' && c <= L'z') ||
            (c >= L'A' && c <= L'Z') ||
            (c >= L'0' && c <= L'9') ||
            c == L'.' || c == L'-' || c == L'_' ||
            c == L'[' || c == L']' || c == L':';
        if (!allowedAscii && c <= 0x7F) {
            error = L"The address host contains unsupported characters.";
            return false;
        }
    }

    if (!port.empty()) {
        if (port.size() > 5) {
            error = L"The address contains an invalid port.";
            return false;
        }
        int portValue = 0;
        for (wchar_t c : port) {
            if (c < L'0' || c > L'9') {
                error = L"The address contains an invalid port.";
                return false;
            }
            portValue = portValue * 10 + static_cast<int>(c - L'0');
        }
        if (portValue < 1 || portValue > 65535) {
            error = L"The address contains an invalid port.";
            return false;
        }
    }

    normalized = url;
    return true;
}

std::wstring webErrorStatusText(COREWEBVIEW2_WEB_ERROR_STATUS status)
{
    switch (status) {
    case COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN:
        return L"unknown error";
    case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_COMMON_NAME_IS_INCORRECT:
        return L"the server certificate name does not match the address";
    case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_EXPIRED:
        return L"the server certificate has expired";
    case COREWEBVIEW2_WEB_ERROR_STATUS_CLIENT_CERTIFICATE_CONTAINS_ERRORS:
        return L"the client certificate contains errors";
    case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_REVOKED:
        return L"the server certificate has been revoked";
    case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_IS_INVALID:
        return L"the server certificate is invalid";
    case COREWEBVIEW2_WEB_ERROR_STATUS_SERVER_UNREACHABLE:
        return L"the server is unreachable";
    case COREWEBVIEW2_WEB_ERROR_STATUS_TIMEOUT:
        return L"the connection timed out";
    case COREWEBVIEW2_WEB_ERROR_STATUS_ERROR_HTTP_INVALID_SERVER_RESPONSE:
        return L"the server returned an invalid response";
    case COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_ABORTED:
        return L"the connection was aborted";
    case COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_RESET:
        return L"the connection was reset";
    case COREWEBVIEW2_WEB_ERROR_STATUS_DISCONNECTED:
        return L"the network connection was lost";
    case COREWEBVIEW2_WEB_ERROR_STATUS_CANNOT_CONNECT:
        return L"the server could not be reached";
    case COREWEBVIEW2_WEB_ERROR_STATUS_HOST_NAME_NOT_RESOLVED:
        return L"the host name could not be resolved";
    case COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED:
        return L"the operation was canceled";
    case COREWEBVIEW2_WEB_ERROR_STATUS_REDIRECT_FAILED:
        return L"the redirect failed";
    case COREWEBVIEW2_WEB_ERROR_STATUS_UNEXPECTED_ERROR:
        return L"an unexpected error occurred";
    case COREWEBVIEW2_WEB_ERROR_STATUS_VALID_AUTHENTICATION_CREDENTIALS_REQUIRED:
        return L"valid authentication credentials are required";
    case COREWEBVIEW2_WEB_ERROR_STATUS_VALID_PROXY_AUTHENTICATION_REQUIRED:
        return L"valid proxy authentication credentials are required";
    default:
        return L"unknown error";
    }
}

} // namespace

WebViewManager::WebViewManager()
    : m_callbackState(std::make_shared<CallbackState>())
{
}

WebViewManager::~WebViewManager()
{
    shutdown();
}

bool WebViewManager::initialize(HWND parentWnd)
{
    if (m_state == State::Initializing || m_state == State::Ready) {
        return true;
    }

    if (parentWnd == nullptr || !IsWindow(parentWnd)) {
        setFailure(L"Cannot initialize WebView2 because the application window is not valid.");
        return false;
    }

    if (m_state == State::Failed) {
        removeEventHandlers();
        if (m_controller) {
            m_controller->Close();
            m_controller.Reset();
        }
        m_webView.Reset();
        m_environment.Reset();
        m_environmentHandler.Reset();
        m_controllerHandler.Reset();
    }

    m_parentWnd = parentWnd;
    m_callbackState->owner.store(this);
    m_state = State::Initializing;
    m_lastError.clear();
    return createEnvironment();
}

bool WebViewManager::createEnvironment()
{
    // Optional diagnostic override: lets tests point WebView2 at a folder
    // that does not contain a Runtime to exercise the failure path.
    wchar_t runtimeFolder[MAX_PATH]{};
    const DWORD runtimeFolderLength = GetEnvironmentVariableW(
        L"ANSWERED_WEBVIEW_RUNTIME_FOLDER", runtimeFolder, MAX_PATH);
    m_browserExecutableFolder.clear();
    if (runtimeFolderLength > 0 && runtimeFolderLength < MAX_PATH) {
        m_browserExecutableFolder = runtimeFolder;
    }

    // The SDK being present does not mean the Runtime is installed.
    LPWSTR version = nullptr;
    const HRESULT versionResult = GetAvailableCoreWebView2BrowserVersionString(
        m_browserExecutableFolder.empty() ? nullptr : m_browserExecutableFolder.c_str(),
        &version);

    if (FAILED(versionResult) || version == nullptr) {
        if (version != nullptr) {
            CoTaskMemFree(version);
        }

        std::wstring message = m_browserExecutableFolder.empty()
            ? L"The Microsoft Edge WebView2 Runtime is not installed. Install it from "
              L"https://developer.microsoft.com/microsoft-edge/webview2/ and restart Answered."
            : L"The Microsoft Edge WebView2 Runtime was not found at the configured "
              L"ANSWERED_WEBVIEW_RUNTIME_FOLDER path. Install the Runtime from "
              L"https://developer.microsoft.com/microsoft-edge/webview2/ and restart Answered.";
        setFailure(message, versionResult);
        return false;
    }

    m_runtimeVersion = version;
    CoTaskMemFree(version);
    Logger::get().info("WebView2 Runtime version: " + answered::to_utf8(m_runtimeVersion));

    wchar_t localAppData[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH) == 0) {
        setFailure(L"Unable to locate %LOCALAPPDATA% for the WebView2 user data folder.");
        return false;
    }

    m_userDataFolder = std::wstring(localAppData) + L"\\Answered\\WebView2" +
        m_userDataFolderSuffix;
    std::error_code directoryError;
    std::filesystem::create_directories(m_userDataFolder, directoryError);
    if (directoryError) {
        Logger::get().warn("Could not create the WebView2 user data folder: " +
            directoryError.message() + " (path: " + answered::to_utf8(m_userDataFolder) + ")");
    }

    m_state = State::Initializing;
    m_lastError.clear();

    std::shared_ptr<CallbackState> state = m_callbackState;
    m_environmentHandler = Microsoft::WRL::Callback<
        ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
        [state](HRESULT errorCode, ICoreWebView2Environment* environment) -> HRESULT {
            if (WebViewManager* owner = state->owner.load()) {
                owner->handleEnvironmentCreated(errorCode, environment);
            }
            return S_OK;
        });

    if (m_environmentHandler == nullptr) {
        setFailure(L"Could not allocate the WebView2 environment callback.");
        return false;
    }

    const HRESULT result = CreateCoreWebView2EnvironmentWithOptions(
        m_browserExecutableFolder.empty() ? nullptr : m_browserExecutableFolder.c_str(),
        m_userDataFolder.c_str(),
        nullptr,
        m_environmentHandler.Get());

    if (FAILED(result)) {
        setFailure(L"WebView2 environment creation could not be started. "
                   L"Check that the Runtime is installed and its data folder is writable.",
                   result);
        return false;
    }

    Logger::get().info("WebView2 environment creation started (data folder: " +
        answered::to_utf8(m_userDataFolder) + ")");
    return true;
}

void WebViewManager::handleEnvironmentCreated(
    HRESULT errorCode, ICoreWebView2Environment* environment)
{
    if (m_state != State::Initializing) {
        return;
    }

    if (FAILED(errorCode) || environment == nullptr) {
        setFailure(L"WebView2 environment creation failed. The Runtime may be missing, "
                   L"blocked by policy, or its data folder may not be writable. "
                   L"Install or repair the Microsoft Edge WebView2 Runtime from "
                   L"https://developer.microsoft.com/microsoft-edge/webview2/ and restart Answered.",
                   errorCode);
        return;
    }

    m_environment = environment;
    Logger::get().info("WebView2 environment created");

    std::shared_ptr<CallbackState> state = m_callbackState;
    m_controllerHandler = Microsoft::WRL::Callback<
        ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [state](HRESULT controllerError, ICoreWebView2Controller* controller) -> HRESULT {
            if (WebViewManager* owner = state->owner.load()) {
                owner->handleControllerCreated(controllerError, controller);
            }
            return S_OK;
        });

    if (m_controllerHandler == nullptr) {
        setFailure(L"Could not allocate the WebView2 controller callback.");
        return;
    }

    const HRESULT result = m_environment->CreateCoreWebView2Controller(
        m_parentWnd, m_controllerHandler.Get());
    if (FAILED(result)) {
        setFailure(L"WebView2 controller creation could not be started.", result);
        return;
    }

    Logger::get().info("WebView2 controller creation started");
}

void WebViewManager::handleControllerCreated(
    HRESULT errorCode, ICoreWebView2Controller* controller)
{
    if (m_state != State::Initializing) {
        return;
    }

    if (FAILED(errorCode) || controller == nullptr) {
        setFailure(L"WebView2 controller creation failed.", errorCode);
        return;
    }

    m_controller = controller;

    const HRESULT coreResult = m_controller->get_CoreWebView2(&m_webView);
    if (FAILED(coreResult) || m_webView == nullptr) {
        setFailure(L"WebView2 did not provide a core browser object.", coreResult);
        return;
    }

    Microsoft::WRL::ComPtr<ICoreWebView2Controller2> controller2;
    if (SUCCEEDED(m_controller.As(&controller2)) && controller2 != nullptr) {
        COREWEBVIEW2_COLOR background{};
        background.A = 255;
        background.R = 255;
        background.G = 255;
        background.B = 255;
        controller2->put_DefaultBackgroundColor(background);
    }

    Microsoft::WRL::ComPtr<ICoreWebView2Settings> settings;
    if (SUCCEEDED(m_webView->get_Settings(&settings)) && settings != nullptr) {
        settings->put_IsStatusBarEnabled(FALSE);
    }

    registerEventHandlers();

    m_state = State::Ready;
    m_appliedBoundsValid = false;
    m_appliedVisibleValid = false;
    updateSource();
    updateHistoryState();
    applyBounds();
    applyVisibility();

    Logger::get().info("WebView2 controller created and ready");
}

void WebViewManager::registerEventHandlers()
{
    if (m_webView == nullptr) {
        return;
    }

    std::shared_ptr<CallbackState> state = m_callbackState;

    m_navigationStartingHandler = Microsoft::WRL::Callback<
        ICoreWebView2NavigationStartingEventHandler>(
        [state](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
            if (WebViewManager* owner = state->owner.load()) {
                owner->onNavigationStarting(args);
            }
            return S_OK;
        });
    if (m_navigationStartingHandler != nullptr) {
        if (FAILED(m_webView->add_NavigationStarting(
                m_navigationStartingHandler.Get(), &m_navigationStartingToken))) {
            m_navigationStartingToken = {};
            Logger::get().warn("Could not subscribe to WebView2 NavigationStarting");
        }
    }

    m_navigationCompletedHandler = Microsoft::WRL::Callback<
        ICoreWebView2NavigationCompletedEventHandler>(
        [state](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
            if (WebViewManager* owner = state->owner.load()) {
                owner->onNavigationCompleted(args);
            }
            return S_OK;
        });
    if (m_navigationCompletedHandler != nullptr) {
        if (FAILED(m_webView->add_NavigationCompleted(
                m_navigationCompletedHandler.Get(), &m_navigationCompletedToken))) {
            m_navigationCompletedToken = {};
            Logger::get().warn("Could not subscribe to WebView2 NavigationCompleted");
        }
    }

    m_sourceChangedHandler = Microsoft::WRL::Callback<
        ICoreWebView2SourceChangedEventHandler>(
        [state](ICoreWebView2*, ICoreWebView2SourceChangedEventArgs*) -> HRESULT {
            if (WebViewManager* owner = state->owner.load()) {
                owner->onSourceChanged();
            }
            return S_OK;
        });
    if (m_sourceChangedHandler != nullptr) {
        if (FAILED(m_webView->add_SourceChanged(
                m_sourceChangedHandler.Get(), &m_sourceChangedToken))) {
            m_sourceChangedToken = {};
            Logger::get().warn("Could not subscribe to WebView2 SourceChanged");
        }
    }

    m_historyChangedHandler = Microsoft::WRL::Callback<
        ICoreWebView2HistoryChangedEventHandler>(
        [state](ICoreWebView2*, IUnknown*) -> HRESULT {
            if (WebViewManager* owner = state->owner.load()) {
                owner->onHistoryChanged();
            }
            return S_OK;
        });
    if (m_historyChangedHandler != nullptr) {
        if (FAILED(m_webView->add_HistoryChanged(
                m_historyChangedHandler.Get(), &m_historyChangedToken))) {
            m_historyChangedToken = {};
            Logger::get().warn("Could not subscribe to WebView2 HistoryChanged");
        }
    }

    m_newWindowRequestedHandler = Microsoft::WRL::Callback<
        ICoreWebView2NewWindowRequestedEventHandler>(
        [state](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
            if (WebViewManager* owner = state->owner.load()) {
                owner->onNewWindowRequested(args);
            }
            return S_OK;
        });
    if (m_newWindowRequestedHandler != nullptr) {
        if (FAILED(m_webView->add_NewWindowRequested(
                m_newWindowRequestedHandler.Get(), &m_newWindowRequestedToken))) {
            m_newWindowRequestedToken = {};
            Logger::get().warn("Could not subscribe to WebView2 NewWindowRequested");
        }
    }
}

void WebViewManager::removeEventHandlers()
{
    if (m_webView != nullptr) {
        if (m_navigationStartingToken.value != 0) {
            m_webView->remove_NavigationStarting(m_navigationStartingToken);
            m_navigationStartingToken = {};
        }
        if (m_navigationCompletedToken.value != 0) {
            m_webView->remove_NavigationCompleted(m_navigationCompletedToken);
            m_navigationCompletedToken = {};
        }
        if (m_sourceChangedToken.value != 0) {
            m_webView->remove_SourceChanged(m_sourceChangedToken);
            m_sourceChangedToken = {};
        }
        if (m_historyChangedToken.value != 0) {
            m_webView->remove_HistoryChanged(m_historyChangedToken);
            m_historyChangedToken = {};
        }
        if (m_newWindowRequestedToken.value != 0) {
            m_webView->remove_NewWindowRequested(m_newWindowRequestedToken);
            m_newWindowRequestedToken = {};
        }
    }

    m_navigationStartingHandler.Reset();
    m_navigationCompletedHandler.Reset();
    m_sourceChangedHandler.Reset();
    m_historyChangedHandler.Reset();
    m_newWindowRequestedHandler.Reset();
}

void WebViewManager::shutdown()
{
    const bool hadResources = m_environment != nullptr || m_controller != nullptr ||
        m_webView != nullptr || m_state != State::NotInitialized;
    if (!hadResources) {
        return;
    }

    // Invalidate any outstanding asynchronous callback before closing.
    m_callbackState->owner.store(nullptr);

    removeEventHandlers();

    if (m_controller != nullptr) {
        m_controller->put_IsVisible(FALSE);
        m_controller->Close();
        m_controller.Reset();
    }

    m_webView.Reset();
    m_environment.Reset();
    m_environmentHandler.Reset();
    m_controllerHandler.Reset();

    m_state = State::NotInitialized;
    m_isLoading = false;
    m_canGoBack = false;
    m_canGoForward = false;
    m_visible = false;
    m_appliedVisible = false;
    m_appliedVisibleValid = false;
    m_hasBounds = false;
    m_appliedBoundsValid = false;
    m_previewCapturedForNavigation = false;
    m_currentUrl.clear();
    m_navigationUrl.clear();
    m_lastError.clear();
    m_stopRequested = false;
    m_parentWnd = nullptr;

    Logger::get().info("WebView2 shutdown complete");
}

void WebViewManager::setBounds(int x, int y, int width, int height)
{
    if (width <= 0 || height <= 0) {
        return;
    }

    RECT bounds{};
    bounds.left = x;
    bounds.top = y;
    bounds.right = x + width;
    bounds.bottom = y + height;

    if (m_hasBounds && EqualRect(&bounds, &m_bounds)) {
        return;
    }

    m_bounds = bounds;
    m_hasBounds = true;
    applyBounds();
}

void WebViewManager::setVisible(bool visible)
{
    if (m_visible == visible) {
        return;
    }

    m_visible = visible;
    applyVisibility();
}

void WebViewManager::applyBounds()
{
    if (m_controller == nullptr || !m_hasBounds) {
        return;
    }

    if (m_appliedBoundsValid && EqualRect(&m_appliedBounds, &m_bounds)) {
        return;
    }

    const HRESULT result = m_controller->put_Bounds(m_bounds);
    if (FAILED(result)) {
        Logger::get().warn("Failed to set WebView2 bounds, hr=" +
            answered::to_utf8(hresultHex(result)));
        return;
    }

    m_appliedBounds = m_bounds;
    m_appliedBoundsValid = true;
    Logger::get().debug("WebView2 bounds: " + std::to_string(m_bounds.left) + "," +
        std::to_string(m_bounds.top) + " " +
        std::to_string(m_bounds.right - m_bounds.left) + "x" +
        std::to_string(m_bounds.bottom - m_bounds.top));
}

void WebViewManager::applyVisibility()
{
    if (m_controller == nullptr) {
        return;
    }

    if (m_appliedVisibleValid && m_appliedVisible == m_visible) {
        return;
    }

    const HRESULT result = m_controller->put_IsVisible(m_visible ? TRUE : FALSE);
    if (FAILED(result)) {
        Logger::get().warn("Failed to set WebView2 visibility, hr=" +
            answered::to_utf8(hresultHex(result)));
        return;
    }

    m_appliedVisible = m_visible;
    m_appliedVisibleValid = true;
}

void WebViewManager::updateSource()
{
    if (m_webView == nullptr) {
        return;
    }

    LPWSTR source = nullptr;
    if (SUCCEEDED(m_webView->get_Source(&source)) && source != nullptr) {
        m_currentUrl = source;
        CoTaskMemFree(source);
    }
}

void WebViewManager::updateHistoryState()
{
    if (m_webView == nullptr) {
        return;
    }

    BOOL value = FALSE;
    if (SUCCEEDED(m_webView->get_CanGoBack(&value))) {
        m_canGoBack = value != FALSE;
    }
    if (SUCCEEDED(m_webView->get_CanGoForward(&value))) {
        m_canGoForward = value != FALSE;
    }
}

void WebViewManager::setFailure(const std::wstring& message, HRESULT errorCode)
{
    m_state = State::Failed;
    m_isLoading = false;
    m_lastError = message;
    if (errorCode != S_OK) {
        m_lastError += L" (HRESULT " + hresultHex(errorCode) + L")";
    }
    Logger::get().error("WebView2: " + answered::to_utf8(m_lastError));
}

bool WebViewManager::navigate(const std::wstring& url)
{
    m_lastError.clear();

    std::wstring normalized;
    std::wstring validationError;
    if (!normalizeHttpUrl(url, normalized, validationError)) {
        m_lastError = validationError;
        Logger::get().warn("WebView2 navigation rejected: " + answered::to_utf8(validationError));
        return false;
    }

    if (m_state != State::Ready || m_webView == nullptr) {
        m_lastError = L"WebView2 is not ready yet. " + getStatusMessage();
        Logger::get().warn("WebView2 navigation rejected: browser is not ready");
        return false;
    }

    const HRESULT result = m_webView->Navigate(normalized.c_str());
    if (FAILED(result)) {
        m_lastError = L"WebView2 rejected the navigation request (HRESULT " +
            hresultHex(result) + L").";
        Logger::get().error("WebView2: " + answered::to_utf8(m_lastError));
        return false;
    }

    Logger::get().info("WebView2 navigating to: " + answered::to_utf8(normalized));
    return true;
}

void WebViewManager::goBack()
{
    if (m_state != State::Ready || m_webView == nullptr) {
        return;
    }
    m_webView->GoBack();
    Logger::get().info("WebView2 back requested");
}

void WebViewManager::goForward()
{
    if (m_state != State::Ready || m_webView == nullptr) {
        return;
    }
    m_webView->GoForward();
    Logger::get().info("WebView2 forward requested");
}

void WebViewManager::reload()
{
    if (m_state != State::Ready || m_webView == nullptr) {
        return;
    }
    m_webView->Reload();
    Logger::get().info("WebView2 reload requested");
}

void WebViewManager::stop()
{
    if (m_state != State::Ready || m_webView == nullptr) {
        return;
    }
    m_webView->Stop();
    m_stopRequested = true;
    Logger::get().info("WebView2 stop requested");
}

std::wstring WebViewManager::getStatusMessage() const
{
    switch (m_state) {
    case State::NotInitialized:
        return L"Not initialized";
    case State::Initializing:
        if (!m_runtimeVersion.empty()) {
            return L"Starting WebView2 Runtime " + m_runtimeVersion + L"...";
        }
        return L"Starting WebView2...";
    case State::Ready:
        return m_isLoading ? L"Loading..." : L"Ready";
    case State::Failed:
        return L"WebView2 is unavailable";
    default:
        return L"Unknown state";
    }
}

void WebViewManager::onNavigationStarting(ICoreWebView2NavigationStartingEventArgs* args)
{
    m_isLoading = true;
    m_stopRequested = false;
    m_previewCapturedForNavigation = false;
    m_lastError.clear();

    if (args != nullptr) {
        LPWSTR uri = nullptr;
        if (SUCCEEDED(args->get_Uri(&uri)) && uri != nullptr) {
            m_navigationUrl = uri;
            m_currentUrl = uri;
            CoTaskMemFree(uri);
        }
    }

    Logger::get().info("WebView2 navigation started: " + answered::to_utf8(m_navigationUrl));
}

void WebViewManager::onNavigationCompleted(ICoreWebView2NavigationCompletedEventArgs* args)
{
    m_isLoading = false;

    BOOL success = FALSE;
    COREWEBVIEW2_WEB_ERROR_STATUS errorStatus = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
    if (args != nullptr) {
        args->get_IsSuccess(&success);
        args->get_WebErrorStatus(&errorStatus);
    }

    updateSource();
    updateHistoryState();

    if (success == FALSE) {
        if (m_stopRequested || errorStatus == COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED) {
            m_stopRequested = false;
            m_lastError.clear();
            Logger::get().info("WebView2 navigation stopped: " +
                answered::to_utf8(m_navigationUrl.empty() ? m_currentUrl : m_navigationUrl));
            return;
        }

        m_stopRequested = false;
        const std::wstring failedUrl = m_navigationUrl.empty() ? m_currentUrl : m_navigationUrl;
        m_lastError = L"Failed to load " + failedUrl + L": " +
            webErrorStatusText(errorStatus) + L".";
        Logger::get().warn("WebView2 navigation failed (" + answered::to_utf8(failedUrl) +
            "): " + answered::to_utf8(webErrorStatusText(errorStatus)));
        return;
    }

    m_stopRequested = false;
    Logger::get().info("WebView2 navigation completed: " + answered::to_utf8(m_currentUrl));

    if (m_webView != nullptr) {
        LPWSTR title = nullptr;
        if (SUCCEEDED(m_webView->get_DocumentTitle(&title)) && title != nullptr) {
            if (title[0] != L'\0') {
                Logger::get().info("WebView2 page title: " + answered::to_utf8(title));
            }
            CoTaskMemFree(title);
        }
    }

    capturePreviewForDiagnostics();
}

void WebViewManager::onSourceChanged()
{
    updateSource();
    updateHistoryState();
}

void WebViewManager::onHistoryChanged()
{
    updateHistoryState();
}

void WebViewManager::onNewWindowRequested(ICoreWebView2NewWindowRequestedEventArgs* args)
{
    if (args == nullptr) {
        return;
    }

    // This application has a single view: keep popup navigation in it instead
    // of opening an uncontrolled top-level window.
    args->put_Handled(TRUE);

    LPWSTR uri = nullptr;
    if (FAILED(args->get_Uri(&uri)) || uri == nullptr) {
        return;
    }

    const std::wstring target = uri;
    CoTaskMemFree(uri);

    std::wstring normalized;
    std::wstring error;
    if (m_webView != nullptr && normalizeHttpUrl(target, normalized, error)) {
        m_webView->Navigate(normalized.c_str());
        Logger::get().info("WebView2 popup redirected into the main view: " +
            answered::to_utf8(normalized));
    } else {
        Logger::get().warn("WebView2 blocked a popup with an unsupported address: " +
            answered::to_utf8(target));
    }
}

void WebViewManager::capturePreviewForDiagnostics()
{
    if (m_webView == nullptr || m_previewCapturedForNavigation) {
        return;
    }

    wchar_t captureBase[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"ANSWERED_WEBVIEW_CAPTURE", captureBase, MAX_PATH) == 0) {
        return;
    }

    Microsoft::WRL::ComPtr<IStream> stream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) || stream == nullptr) {
        Logger::get().warn("Could not allocate a stream for the WebView2 preview capture");
        return;
    }

    const std::wstring capturePath = std::wstring(captureBase) + L".png";

    auto handler = Microsoft::WRL::Callback<ICoreWebView2CapturePreviewCompletedHandler>(
        [stream, capturePath](HRESULT errorCode) -> HRESULT {
            if (FAILED(errorCode)) {
                Logger::get().warn("WebView2 preview capture failed, hr=" +
                    answered::to_utf8(hresultHex(errorCode)));
                return S_OK;
            }

            HGLOBAL global = nullptr;
            if (FAILED(GetHGlobalFromStream(stream.Get(), &global)) || global == nullptr) {
                Logger::get().warn("WebView2 preview capture produced no data");
                return S_OK;
            }

            const SIZE_T size = GlobalSize(global);
            void* data = GlobalLock(global);
            if (data == nullptr || size == 0) {
                if (data != nullptr) {
                    GlobalUnlock(global);
                }
                Logger::get().warn("WebView2 preview capture produced an empty image");
                return S_OK;
            }

            std::ofstream file(answered::to_utf8(capturePath), std::ios::binary);
            if (file.is_open()) {
                file.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
                file.close();
                Logger::get().info("WebView2 preview captured to " +
                    answered::to_utf8(capturePath));
            } else {
                Logger::get().warn("Could not write the WebView2 preview capture to " +
                    answered::to_utf8(capturePath));
            }

            GlobalUnlock(global);
            return S_OK;
        });

    if (handler == nullptr) {
        Logger::get().warn("Could not allocate the WebView2 preview capture callback");
        return;
    }

    const HRESULT result = m_webView->CapturePreview(
        COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream.Get(), handler.Get());
    if (FAILED(result)) {
        Logger::get().warn("WebView2 preview capture could not be started, hr=" +
            answered::to_utf8(hresultHex(result)));
        return;
    }

    m_previewCapturedForNavigation = true;
}

} // namespace answered
