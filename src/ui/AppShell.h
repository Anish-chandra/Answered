#pragma once

#include <string>

#include "ui/PlatformRegistry.h"
#include "ui/CompatibilityScanner.h"
#include "ui/SystemInfo.h"
#include "ui/ProcessExplorerUI.h"
#include "ui/WindowExplorerUI.h"
#include "ui/DeviceMonitorUI.h"
#include "ui/NetworkMonitorUI.h"
#include "ui/BrowserUI.h"
#include "ui/Authentication.h"
#include "ui/Settings.h"
#include "ui/Logs.h"
#include "ui/About.h"

#include "platforms/PlatformDatabase.h"
#include "platforms/CompatibilityEngine.h"
#include "windows/SystemInfo.h"
#include "windows/ProcessExplorer.h"
#include "windows/WindowExplorer.h"
#include "windows/DeviceMonitor.h"
#include "windows/NetworkManager.h"
#include "browser/WebViewManager.h"
#include "auth/SupabaseClient.h"
#include "auth/OAuthManager.h"

namespace answered {

namespace ai {
class ProviderRegistry;
}

class ConversationManager;

// Main application shell: sidebar navigation, dashboard and screen hosting.
class AppShell
{
public:
    AppShell() = default;
    ~AppShell() = default;

    void initialize(HWND hwnd);
    void shutdown();
    void render();

    // Lets the Settings screen list the registered providers and models.
    void setAiProviderRegistry(const ai::ProviderRegistry* registry);

    // Conversation/session management hosted in the Dashboard.
    void setConversationManager(ConversationManager* conversations);

private:
    enum class Section {
        Dashboard,
        Conversations,
        Modules,
        SystemInfo,
        Platforms,
        Compatibility,
        Processes,
        Windows,
        Devices,
        Network,
        Browser,
        Authentication,
        Settings,
        Logs,
        About
    };

    void applyStyle();
    void renderSidebar();
    void renderDashboard();
    void renderConversations();
    void renderModules();
    void renderActiveScreen();
    const char* activeScreenTitle() const;

    HWND m_hwnd{nullptr};
    Section m_activeSection{Section::Dashboard};

    // Conversations screen (Dashboard-hosted session management).
    ConversationManager* m_conversations{nullptr};
    char m_conversationSearch[256]{};
    char m_conversationRename[256]{};
    std::string m_conversationRenameId;
    std::string m_conversationDeleteId;
    std::string m_conversationDeleteTitle;
    std::string m_conversationError;
    bool m_openConversationDelete{false};
    bool m_showArchivedConversations{false};

    // Content area rectangle (screen space), refreshed every frame
    float m_contentX{0.0f};
    float m_contentY{0.0f};
    float m_contentW{0.0f};
    float m_contentH{0.0f};

    // UI screens
    PlatformRegistry m_platformRegistry;
    CompatibilityScanner m_compatibilityScanner;
    SystemInfoUI m_systemInfoUI;
    ProcessExplorerUI m_processExplorerUI;
    WindowExplorerUI m_windowExplorerUI;
    DeviceMonitorUI m_deviceMonitorUI;
    NetworkMonitorUI m_networkMonitorUI;
    BrowserUI m_browserUI;
    Authentication m_authentication;
    Settings m_settingsUI;
    Logs m_logs;
    About m_about;

    // Services backing the screens
    PlatformDatabase m_platformDatabase;    CompatibilityEngine m_compatibilityEngine;
    answered::SystemInfo m_systemInfo;
    ProcessExplorer m_processExplorer;
    WindowEnumerator m_windowEnumerator;
    DeviceMonitor m_deviceMonitor;
    NetworkManager m_networkManager;
    WebViewManager m_webViewManager;
    SupabaseClient m_supabaseClient;
    OAuthManager m_oauthManager;
};

} // namespace answered
