#pragma once

#include <windows.h>

#include <memory>
#include <string>

#include "Logger.h"
#include "ConfigManager.h"
#include "EventManager.h"
#include "renderer/Renderer.h"
#include "renderer/ImGuiManager.h"
#include "core/TrayIcon.h"

namespace answered {

class Application;
class AppShell;
class AssistantUI;
class AiProfileManager;
class ConversationManager;

namespace ai {
class AiEngine;
}

// Window class shared by the floating Assistant window. Registered once during
// startup and unregistered during shutdown.
inline constexpr wchar_t kAssistantWindowClass[] = L"AnsweredAssistantWindow";

class MainWindow
{
public:
    MainWindow(HINSTANCE hInstance, Application* app);
    virtual ~MainWindow();

    bool create(const std::wstring& className);
    void destroy();
    HWND getHandle() const { return m_hwnd; }

    static LRESULT CALLBACK windowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

private:
    HINSTANCE m_hInstance;
    Application* m_app;
    HWND m_hwnd;
    WNDCLASSEXW m_wc{};
    std::wstring m_className;
};

class Application
{
public:
    Application(HINSTANCE hInstance, int nCmdShow);
    virtual ~Application();

    int run();
    void shutdown();

private:
    bool initialize();

    // Floating Assistant window and its independent ImGui context.
    bool createAssistantWindow();
    void renderAssistantUI();
    void updateAssistantGeometryPersistence(bool force);

    void onSize(UINT nType, int cx, int cy);
    void onCommand(WPARAM wParam);
    void onClose();

    HINSTANCE m_hInstance{nullptr};
    int m_nCmdShow{0};

    bool m_running{false};
    bool m_shuttingDown{false};
    std::wstring m_appliedTheme;
    // Phase 9F-E: live appearance tracking (re-applied when Settings change).
    float m_appliedUiScale{-1.0f};
    float m_appliedAssistantOpacity{-1.0f};
    bool m_appliedAssistantAlwaysOnTop{false};

    std::unique_ptr<MainWindow> m_mainWindow;
    std::unique_ptr<answered::renderer::Renderer> m_renderer;
    std::unique_ptr<AppShell> m_appShell;
    std::unique_ptr<answered::TrayIcon> m_tray;

    ImGuiContext* m_dashboardImGuiContext{nullptr};
    ImGuiContext* m_assistantImGuiContext{nullptr};
    HWND m_assistantWindow{nullptr};

    RECT m_lastAssistantRect{};
    RECT m_pendingAssistantRect{};
    bool m_pendingAssistantRectValid{false};
    ULONGLONG m_pendingAssistantRectSince{0};

    std::unique_ptr<AssistantUI> m_assistantUI;
    std::unique_ptr<answered::ai::AiEngine> m_aiEngine;
    std::unique_ptr<AiProfileManager> m_aiProfiles;
    std::unique_ptr<ConversationManager> m_conversations;
};

} // namespace answered
