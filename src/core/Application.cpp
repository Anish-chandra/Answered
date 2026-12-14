#include "pch.h"
#include "Application.h"

#include <windows.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <memory>
#include <filesystem>

#include "core/Utf8.h"
#include "core/TrayIcon.h"
#include "core/WindowGeometry.h"
#include "core/HotkeyManager.h"
#include "core/SafeWin32.h"
#include "core/AiProfileManager.h"
#include "core/ConversationManager.h"
#include "ai/AiEngine.h"
#include "ai/providers/AnthropicProvider.h"
#include "ai/providers/DeepSeekProvider.h"
#include "ai/providers/GeminiProvider.h"
#include "ai/providers/GroqProvider.h"
#include "ai/providers/OllamaProvider.h"
#include "ai/providers/OpenAiProvider.h"
#include "ai/providers/ZaiProvider.h"
#include "ui/AppShell.h"
#include "ui/AssistantUI.h"
#include "ui/Theme.h"

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shcore.lib")

// Defined in main.cpp. The same window procedure serves both top-level windows
// and routes input to the matching ImGui context by HWND.
LRESULT CALLBACK WndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

// Window/context handles shared with the window procedure (main.cpp).
extern HWND g_mainWindowHandle;
extern HWND g_assistantWindow;
extern ImGuiContext* g_dashboardImGuiContext;
extern ImGuiContext* g_assistantImGuiContext;

namespace answered {

// Map our DPIAwareness enum to Windows PROCESS_DPI_AWARENESS values
inline PROCESS_DPI_AWARENESS MapDpiAwareness(DPIAwareness awareness)
{
    switch (awareness) {
        case DPIAwareness::Unaware:          return PROCESS_DPI_UNAWARE;
        case DPIAwareness::SystemAware:      return PROCESS_SYSTEM_DPI_AWARE;
        case DPIAwareness::PerMonitorAware:  return PROCESS_PER_MONITOR_DPI_AWARE;
        case DPIAwareness::PerMonitorDPIAware:
        default:                             return PROCESS_PER_MONITOR_DPI_AWARE;
    }
}

Application::Application(HINSTANCE hInstance, int nCmdShow)
    : m_hInstance(hInstance)
    , m_nCmdShow(nCmdShow)
    , m_running(false)
    , m_tray(nullptr)
    , m_mainWindow(nullptr)
    , m_renderer(nullptr)
    , m_appShell(nullptr)
{
}

Application::~Application()
{
    shutdown();
}

bool Application::initialize()
{
    // Initialize logging in the local app data directory
    {
        wchar_t localAppData[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH) > 0) {
            std::wstring logDir = std::wstring(localAppData) + L"\\Answered";
            std::filesystem::create_directories(logDir);
            Logger::init(answered::to_utf8(logDir + L"\\answered.log"));
        } else {
            Logger::init("answered.log");
        }
    }
    Logger::get().info("Answered application initializing...");

    // Initialize configuration
    if (!ConfigManager::get().initialize()) {
        Logger::get().error("Failed to initialize configuration");
        return false;
    }

    // Initialize event manager
    EventManager::get().initialize();

    // Set DPI awareness using config settings with proper mapping
    PROCESS_DPI_AWARENESS dpiAwareness = MapDpiAwareness(ConfigManager::get().getSettings().m_dpiAwareness);
    HRESULT hr = SetProcessDpiAwareness(dpiAwareness);
    if (FAILED(hr)) {
        Logger::get().warn("Failed to set DPI awareness, using system default");
    }

    // Create main window
    m_mainWindow = std::make_unique<MainWindow>(m_hInstance, this);
    if (!m_mainWindow->create(L"AnsweredMain")) {
        Logger::get().error("Failed to create main window");
        return false;
    }
    g_mainWindowHandle = m_mainWindow->getHandle();

    // Global hotkeys are owned by HotkeyManager (single registration
    // authority). It is initialized near the end of startup, once the
    // Assistant UI exists, so actions can be routed to it.

    // System tray icon. Created once; removed in shutdown.
    m_tray = std::make_unique<TrayIcon>();
    if (!m_tray->create(m_mainWindow->getHandle(), m_hInstance)) {
        Logger::get().warn("System tray icon unavailable");
    }

    // Initialize renderer
    answered::renderer::Renderer::CreateParams params{};
    params.hwnd = m_mainWindow->getHandle();
    params.width = 1280;
    params.height = 720;

    m_renderer = std::make_unique<answered::renderer::Renderer>(params);
    if (!m_renderer->initialize()) {
        Logger::get().error("Failed to initialize renderer");
        return false;
    }

    // Initialize the primary (Dashboard) ImGui context and backends.
    if (!ImGuiManager::get().initialize(m_mainWindow->getHandle(), m_renderer->getDevice(), m_renderer->getDeviceContext())) {
        Logger::get().error("Failed to initialize ImGui");
        return false;
    }
    m_dashboardImGuiContext = ImGuiManager::get().getContext();
    g_dashboardImGuiContext = m_dashboardImGuiContext;

    // Create the floating Assistant window and its own ImGui context. The
    // context shares the renderer's D3D11 device/context but has independent
    // Win32/DX11 backend data so each window receives its own input.
    if (createAssistantWindow()) {
        if (!m_renderer->initializeAssistantSwapChain(m_assistantWindow)) {
            Logger::get().warn("Assistant swap chain unavailable; assistant window will not render");
        }

        m_assistantImGuiContext = ImGuiManager::get().createContext(
            m_assistantWindow, m_renderer->getDevice(), m_renderer->getDeviceContext());
        if (!m_assistantImGuiContext) {
            Logger::get().warn("Assistant ImGui context unavailable; assistant window will not render");
        }
        g_assistantImGuiContext = m_assistantImGuiContext;

        // Give the Assistant context the same palette and UI scale as the
        // Dashboard. Each ImGui context owns its own style, so this has to be
        // applied while the Assistant context is current.
        if (m_assistantImGuiContext) {
            ImGui::SetCurrentContext(m_assistantImGuiContext);
            const SettingsData appearance = ConfigManager::get().getSettings();
            ui::applyAnsweredStyle(appearance.m_theme == L"light", appearance.m_uiScale);
        }

        // createContext restores the previous context; make the intent explicit.
        ImGui::SetCurrentContext(m_dashboardImGuiContext);
    }

    // Initialize the floating Assistant UI. It keeps its message history in
    // memory only and performs no AI/provider work in this phase.
    m_assistantUI = std::make_unique<AssistantUI>();

    // AI engine. Providers are registered during startup, before the worker
    // thread starts: the registry is never mutated while requests execute
    // (the AiEngine owns the registry for its whole lifetime).
    m_aiEngine = std::make_unique<ai::AiEngine>();
    m_aiEngine->registry().registerProvider(std::make_unique<ai::OpenAiProvider>());
    m_aiEngine->registry().registerProvider(std::make_unique<ai::GroqProvider>());
    m_aiEngine->registry().registerProvider(std::make_unique<ai::DeepSeekProvider>());
    m_aiEngine->registry().registerProvider(std::make_unique<ai::ZaiProvider>());
    m_aiEngine->registry().registerProvider(std::make_unique<ai::AnthropicProvider>());
    m_aiEngine->registry().registerProvider(std::make_unique<ai::GeminiProvider>());

    // Local Ollama: no cloud key. The server URL and model are stored as
    // non-secret settings; the provider keeps the URL for the worker thread.
    ai::OllamaProvider::Config ollamaConfig;
    ollamaConfig.baseUrl = ConfigManager::get().getSetting(
        L"ollama_base_url", L"http://localhost:11434");
    ollamaConfig.defaultModel.clear();
    auto ollamaProvider = std::make_unique<ai::OllamaProvider>(ollamaConfig);
    ai::OllamaProvider* ollama = ollamaProvider.get();
    m_aiEngine->registry().registerProvider(std::move(ollamaProvider));

    m_aiEngine->initialize();
    m_assistantUI->setEngine(m_aiEngine.get());
    m_assistantUI->setOllamaProvider(ollama);

    // Phase 7: profiles are application-owned long-lived state. The UI receives
    // snapshots; the manager persists through the existing ConfigManager
    // settings file (atomic write, same file as provider/model selection).
    m_aiProfiles = std::make_unique<AiProfileManager>();
    m_aiProfiles->initialize(
        ConfigManager::get().getAiProfilesJson(),
        answered::to_utf8(ConfigManager::get().getActiveAiProfileId()),
        [](const nlohmann::json& profiles, const std::string& activeId) {
            return ConfigManager::get().setAiProfileData(
                profiles, answered::from_utf8(activeId));
        });
    const std::string profileWarning = m_aiProfiles->lastWarning();
    if (!profileWarning.empty()) {
        Logger::get().warn("AI profiles: " + profileWarning);
    }
    Logger::get().info("AI profiles initialized: " +
        std::to_string(m_aiProfiles->profiles().size()) + " profile(s)");
    m_assistantUI->setProfileManager(m_aiProfiles.get());

    // Phase 8D: the conversation collection is application-owned long-lived
    // state, like profiles. AssistantUI receives the manager and submits
    // edits; the manager persists through ConfigManager's atomic settings
    // write (same file as the other non-secret state).
    m_conversations = std::make_unique<ConversationManager>();
    m_conversations->initialize(
        ConfigManager::get().getConversationsJson(),
        answered::to_utf8(ConfigManager::get().getActiveConversationId()),
        [](const nlohmann::json& conversations, const std::string& activeId) {
            return ConfigManager::get().setConversationData(
                conversations, answered::from_utf8(activeId));
        });
    const std::string conversationWarning = m_conversations->lastWarning();
    if (!conversationWarning.empty()) {
        Logger::get().warn("Conversations: " + conversationWarning);
    }
    Logger::get().info("Conversations initialized: " +
        std::to_string(m_conversations->conversations().size()) + " conversation(s)");
    m_assistantUI->setConversationManager(m_conversations.get());

    // Assistant wiring: the capture preview texture uses the shared D3D11
    // device, and the Dashboard button restores the existing main window
    // instead of creating a duplicate.
    m_assistantUI->setD3DDevice(m_renderer->getDevice(),
                                m_renderer->getDeviceContext());
    m_assistantUI->setImGuiContext(m_assistantImGuiContext);
    HWND dashboardHandle = m_mainWindow ? m_mainWindow->getHandle() : nullptr;
    m_assistantUI->setOpenDashboardCallback([dashboardHandle]() {
        if (dashboardHandle == nullptr || !::IsWindow(dashboardHandle)) {
            return;
        }
        if (::IsIconic(dashboardHandle)) {
            ::ShowWindow(dashboardHandle, SW_RESTORE);
        } else {
            ::ShowWindow(dashboardHandle, SW_SHOW);
        }
        ::SetForegroundWindow(dashboardHandle);
    });

    // Initialize the application shell (sidebar, dashboard and screens)
    m_appShell = std::make_unique<AppShell>();
    m_appShell->initialize(m_mainWindow->getHandle());
    // The Settings screen lists the registered AI providers and models.
    m_appShell->setAiProviderRegistry(&m_aiEngine->registry());
    // Conversation/session management lives in the Dashboard now that the
    // floating Assistant is compact.
    m_appShell->setConversationManager(m_conversations.get());

    // Single global-hotkey authority. Actions are routed into the existing UI
    // instead of duplicating registration in the window procedure.
    HotkeyManager::get().initialize(m_mainWindow->getHandle());
    HotkeyManager::get().setActionHandler([this](HotkeyManager::Action action) {
        if (!m_assistantUI) {
            return;
        }
        const auto focusAssistant = [this]() {
            if (m_assistantWindow != nullptr) {
                win32::restoreAndFocus(m_assistantWindow);
            }
        };
        switch (action) {
        case HotkeyManager::Action::ToggleAssistant:
            if (m_assistantWindow != nullptr && ::IsWindow(m_assistantWindow)) {
                if (::IsWindowVisible(m_assistantWindow) &&
                    !::IsIconic(m_assistantWindow)) {
                    ::ShowWindow(m_assistantWindow, SW_HIDE);
                } else {
                    win32::restoreAndFocus(m_assistantWindow);
                }
            }
            break;
        case HotkeyManager::Action::OpenAsk:
            focusAssistant();
            m_assistantUI->setActiveSection(AssistantUI::Section::Ask);
            break;
        case HotkeyManager::Action::OpenBrowser:
            focusAssistant();
            m_assistantUI->setActiveSection(AssistantUI::Section::Browser);
            break;
        case HotkeyManager::Action::OpenInterview:
            focusAssistant();
            m_assistantUI->setActiveSection(AssistantUI::Section::Interview);
            break;
        case HotkeyManager::Action::TakeScreenshot:
            focusAssistant();
            m_assistantUI->triggerSnipFromHotkey();
            break;
        case HotkeyManager::Action::ScreenInspect:
            focusAssistant();
            m_assistantUI->triggerInspectFromHotkey();
            break;
        case HotkeyManager::Action::NewConversation:
            focusAssistant();
            m_assistantUI->startNewConversation();
            break;
        case HotkeyManager::Action::StopGeneration:
            m_assistantUI->requestStopGeneration();
            break;
        case HotkeyManager::Action::ToggleInterviewSession:
            focusAssistant();
            m_assistantUI->setActiveSection(AssistantUI::Section::Interview);
            m_assistantUI->toggleInterviewSession();
            break;
        case HotkeyManager::Action::AnswerLastQuestion:
            focusAssistant();
            m_assistantUI->setActiveSection(AssistantUI::Section::Interview);
            m_assistantUI->answerLastQuestion();
            break;
        case HotkeyManager::Action::ToggleAudioListening:
            focusAssistant();
            m_assistantUI->toggleAudioListening();
            break;
        case HotkeyManager::Action::ToggleWindow:
        case HotkeyManager::Action::Quit:
            break; // handled inside HotkeyManager
        }
    });

    m_running = true;
    Logger::get().info("Answered application initialized successfully");
    return true;
}

bool Application::createAssistantWindow()
{
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = ::WndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = m_hInstance;
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszMenuName = nullptr;
    wc.lpszClassName = kAssistantWindowClass;
    wc.hIconSm = LoadIcon(nullptr, IDI_APPLICATION);

    if (!RegisterClassExW(&wc)) {
        const DWORD err = GetLastError();
        if (err != ERROR_CLASS_ALREADY_EXISTS) {
            Logger::get().error("Failed to register assistant window class, err=" + std::to_string(err));
            return false;
        }
    }

    // Restore the Assistant's own geometry. These values are stored under
    // assistant_* keys and never shared with the Dashboard window settings.
    const SettingsData settings = ConfigManager::get().getSettings();
    const int savedWidth = std::max(settings.m_assistantWidth, 320);
    const int savedHeight = std::max(settings.m_assistantHeight, 300);
    const bool hasSavedPosition = (settings.m_assistantX >= 0 && settings.m_assistantY >= 0);

    int windowX = CW_USEDEFAULT;
    int windowY = CW_USEDEFAULT;
    int windowWidth = savedWidth;
    int windowHeight = savedHeight;
    if (hasSavedPosition) {
        RECT saved{ settings.m_assistantX, settings.m_assistantY,
                    settings.m_assistantX + savedWidth,
                    settings.m_assistantY + savedHeight };
        // Recover onto a monitor if the saved position is no longer visible
        // (monitor removed, resolution changed, ...).
        const RECT normalized = answered::normalizeWindowRect(
            nullptr, saved, POINT{ 320, 300 }, true);
        windowX = normalized.left;
        windowY = normalized.top;
        windowWidth = normalized.right - normalized.left;
        windowHeight = normalized.bottom - normalized.top;
    }

    // WS_EX_LAYERED powers the opacity control. The window is fully opaque
    // until an alpha value is applied below.
    HWND hwnd = CreateWindowExW(
        WS_EX_LAYERED,
        kAssistantWindowClass,
        L"Answered Assistant",
        WS_OVERLAPPEDWINDOW,
        windowX, windowY,
        windowWidth, windowHeight,
        nullptr, nullptr, m_hInstance, nullptr);

    if (!hwnd) {
        Logger::get().error("Failed to create assistant window, err=" + std::to_string(GetLastError()));
        return false;
    }

    m_assistantWindow = hwnd;
    g_assistantWindow = hwnd;

    // Apply the persisted Assistant-only window controls.
    const float opacity = std::clamp(settings.m_assistantOpacity, 0.3f, 1.0f);
    SetLayeredWindowAttributes(hwnd, 0, static_cast<BYTE>(opacity * 255.0f + 0.5f), LWA_ALPHA);
    if (settings.m_assistantAlwaysOnTop) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    Logger::get().info("Assistant controls restored: alwaysOnTop=" +
        std::string(settings.m_assistantAlwaysOnTop ? "true" : "false") +
        " opacity=" + std::to_string(opacity));

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    // Remember the initial rectangle so geometry persistence only writes
    // actual user changes.
    RECT initialRect{};
    if (GetWindowRect(hwnd, &initialRect)) {
        m_lastAssistantRect = initialRect;
    }

    Logger::get().info("Assistant window created successfully");
    return true;
}

void Application::renderAssistantUI()
{
    if (m_assistantUI) {
        m_assistantUI->render(m_assistantWindow);
    }
}

void Application::updateAssistantGeometryPersistence(bool force)
{
    if (!m_assistantWindow || !IsWindow(m_assistantWindow)) {
        return;
    }

    // Use the placement's normal rectangle so the saved geometry is correct
    // even while the window is minimized or hidden.
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (!GetWindowPlacement(m_assistantWindow, &placement)) {
        return;
    }
    const RECT rect = placement.rcNormalPosition;
    if (rect.right <= rect.left || rect.bottom <= rect.top) {
        return;
    }

    if (!force && answered::equalRect(rect, m_lastAssistantRect)) {
        m_pendingAssistantRectValid = false;
        return;
    }

    const ULONGLONG now = GetTickCount64();
    if (!m_pendingAssistantRectValid || !answered::equalRect(rect, m_pendingAssistantRect)) {
        m_pendingAssistantRect = rect;
        m_pendingAssistantRectValid = true;
        m_pendingAssistantRectSince = now;
        return;
    }

    // Debounce: only persist once the rectangle has been stable.
    if (!force && now - m_pendingAssistantRectSince < 600) {
        return;
    }

    ConfigManager::get().setAssistantGeometry(
        rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
    m_lastAssistantRect = rect;
    m_pendingAssistantRectValid = false;
    Logger::get().info("Assistant geometry saved: " +
        std::to_string(rect.left) + "," + std::to_string(rect.top) + " " +
        std::to_string(rect.right - rect.left) + "x" + std::to_string(rect.bottom - rect.top));
}

int Application::run()
{
    if (!initialize()) {
        return 1;
    }

    MSG msg{};
    while (m_running) {
        // Drain the whole message queue first, then render one frame.
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                m_running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (!m_running) {
            break;
        }

        // Apply theme and UI scale changes made in Settings immediately to
        // both windows. Each context has its own style, so both are updated.
        const SettingsData appearance = ConfigManager::get().getSettings();
        const std::wstring theme = appearance.m_theme.empty()
            ? std::wstring(L"dark")
            : appearance.m_theme;
        const float uiScale = appearance.m_uiScale;
        if (theme != m_appliedTheme || uiScale != m_appliedUiScale) {
            m_appliedTheme = theme;
            m_appliedUiScale = uiScale;
            const bool lightMode = (theme == L"light");
            if (m_dashboardImGuiContext) {
                ImGui::SetCurrentContext(m_dashboardImGuiContext);
                ui::applyAnsweredStyle(lightMode, uiScale);
            }
            if (m_assistantImGuiContext) {
                ImGui::SetCurrentContext(m_assistantImGuiContext);
                ui::applyAnsweredStyle(lightMode, uiScale);
            }
        }

        // Apply Assistant-only appearance changes (opacity, always on top)
        // immediately as well.
        if (m_assistantWindow != nullptr) {
            const float opacity = std::clamp(appearance.m_assistantOpacity, 0.3f, 1.0f);
            if (opacity != m_appliedAssistantOpacity) {
                m_appliedAssistantOpacity = opacity;
                SetLayeredWindowAttributes(m_assistantWindow, 0,
                    static_cast<BYTE>(opacity * 255.0f + 0.5f), LWA_ALPHA);
            }
            if (appearance.m_assistantAlwaysOnTop != m_appliedAssistantAlwaysOnTop) {
                m_appliedAssistantAlwaysOnTop = appearance.m_assistantAlwaysOnTop;
                SetWindowPos(m_assistantWindow,
                    appearance.m_assistantAlwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST,
                    0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
        }

        // Keep each swap chain in sync with its window's client area.
        if (m_mainWindow) {            RECT clientRect{};
            if (GetClientRect(m_mainWindow->getHandle(), &clientRect)) {
                m_renderer->resize(clientRect.right - clientRect.left,
                                   clientRect.bottom - clientRect.top);
            }
        }
        if (m_assistantWindow && m_renderer->hasAssistantSwapChain()) {
            RECT clientRect{};
            if (GetClientRect(m_assistantWindow, &clientRect)) {
                m_renderer->resizeAssistant(clientRect.right - clientRect.left,
                                            clientRect.bottom - clientRect.top);
            }
        }

        // Persist Assistant moves/resizes once they settle.
        updateAssistantGeometryPersistence(false);

        // Dashboard frame.
        if (m_dashboardImGuiContext != nullptr) {
            ImGui::SetCurrentContext(m_dashboardImGuiContext);
            m_renderer->setUseAssistantRTV(false);
            m_renderer->beginFrame();
            ImGuiManager::get().newFrame();
            m_appShell->render();
            ImGuiManager::get().render();
            m_renderer->endFrame();
        }

        // Assistant frame. Only render when both its context and swap chain
        // were created successfully.
        if (m_assistantImGuiContext && m_renderer->hasAssistantSwapChain()) {
            ImGui::SetCurrentContext(m_assistantImGuiContext);
            m_renderer->setUseAssistantRTV(true);
            m_renderer->beginFrame();
            ImGuiManager::get().newFrame();
            renderAssistantUI();
            ImGuiManager::get().render();
            m_renderer->endFrame();
        }
    }

    // Leave the primary context current for a predictable shutdown.
    ImGui::SetCurrentContext(m_dashboardImGuiContext);
    shutdown();
    return static_cast<int>(msg.wParam);
}

void Application::shutdown()
{
    if (m_shuttingDown) {
        return;
    }
    m_shuttingDown = true;
    m_running = false;

    // Persist the Assistant geometry one final time before its window dies.
    updateAssistantGeometryPersistence(true);

    // Remove the tray icon while the owner window still exists.
    if (m_tray) {
        m_tray->destroy();
        m_tray.reset();
    }

    // Stop the AI engine before the UI and ImGui contexts are destroyed:
    // reject new requests, cancel, join the worker, release queues.
    if (m_aiEngine) {
        m_aiEngine->shutdown();
    }
    m_assistantUI.reset();

    // The Assistant UI is the only consumer of the conversation manager;
    // release it after the UI and before the ImGui contexts it rendered in.
    m_conversations.reset();

    // The Dashboard UI (WebView2, log thread, screens) must shut down while
    // the ImGui contexts it renders with are still alive.
    if (m_appShell) {
        m_appShell->shutdown();
        m_appShell.reset();
    }

    // Destroy the assistant context before the shared device goes away.
    if (m_assistantImGuiContext) {
        ImGuiManager::get().destroyContext(m_assistantImGuiContext);
        m_assistantImGuiContext = nullptr;
        g_assistantImGuiContext = nullptr;
    }

    // Shut down the primary context and its backends.
    ImGui::SetCurrentContext(m_dashboardImGuiContext);
    ImGuiManager::get().shutdown();
    m_dashboardImGuiContext = nullptr;
    g_dashboardImGuiContext = nullptr;

    if (m_renderer) {
        // The Renderer destructor calls shutdown(); reset() is sufficient.
        m_renderer.reset();
    }

    if (m_assistantWindow) {
        if (IsWindow(m_assistantWindow)) {
            DestroyWindow(m_assistantWindow);
        }
        m_assistantWindow = nullptr;
    }
    if (g_assistantWindow) {
        if (IsWindow(g_assistantWindow)) {
            DestroyWindow(g_assistantWindow);
        }
        g_assistantWindow = nullptr;
    }
    UnregisterClassW(kAssistantWindowClass, m_hInstance);

    if (m_mainWindow) {
        HotkeyManager::get().shutdown();
    }

    if (m_mainWindow) {
        m_mainWindow->destroy();
        m_mainWindow.reset();
    }
    g_mainWindowHandle = nullptr;

    EventManager::get().shutdown();
    Logger::get().info("Answered application shutdown complete");
    Logger::get().shutdown();
}

} // namespace answered
