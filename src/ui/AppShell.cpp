#include "pch.h"
#include "ui/AppShell.h"

#include <imgui.h>
#include <commdlg.h>
#include <algorithm>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "core/Utf8.h"
#include "core/ConversationManager.h"
#include "core/ConversationExporter.h"
#include "ui/DashboardModules.h"
#include "ui/Theme.h"

#pragma comment(lib, "comdlg32.lib")

namespace answered {

namespace {

struct NavItem {
    const char* label;
    int section; // matches AppShell::Section values, see renderSidebar
};

// Native Save dialog for conversation export from the Dashboard.
std::string saveConversationDialog(HWND owner, const std::string& defaultName)
{
    wchar_t fileBuffer[MAX_PATH * 2] = L"";
    const std::wstring wideName = answered::from_utf8(defaultName);
    if (!wideName.empty()) {
        wcsncpy_s(fileBuffer, wideName.c_str(), _TRUNCATE);
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Markdown (*.md)\0*.md\0Text (*.txt)\0*.txt\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuffer;
    ofn.nMaxFile = static_cast<DWORD>(sizeof(fileBuffer) / sizeof(fileBuffer[0]));
    ofn.lpstrDefExt = L"md";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) {
        return {};
    }
    return answered::to_utf8(fileBuffer);
}

} // namespace

void AppShell::applyStyle()
{
    const bool lightMode =
        ConfigManager::get().getSetting(L"theme", L"dark") == L"light";
    const float uiScale =
        std::clamp(ConfigManager::get().getSettings().m_uiScale, 0.5f, 2.0f);
    ui::applyAnsweredStyle(lightMode, uiScale);
}

void AppShell::setAiProviderRegistry(const ai::ProviderRegistry* registry)
{
    m_settingsUI.setProviderRegistry(registry);
}

void AppShell::setConversationManager(ConversationManager* conversations)
{
    m_conversations = conversations;
}

void AppShell::initialize(HWND hwnd)
{
    m_hwnd = hwnd;
    applyStyle();

    // Platform database is stored next to the application settings
    std::wstring dbPath = ConfigManager::get().getAppDir() + L"\\platforms.json";
    m_platformDatabase.initialize(dbPath);

    m_oauthManager.initialize();

    // Start WebView2 asynchronously. The browser screen reports progress and
    // any missing-runtime error without blocking startup.
    m_webViewManager.initialize(hwnd);

    // Follow the real application log from a background thread. The viewer
    // only holds a bounded tail in memory.
    m_logs.initialize();

    // Prime the data sources used by the dashboard and the screens
    m_systemInfo.update();
    m_processExplorer.update();
    m_windowEnumerator.update();
    m_deviceMonitor.update();
    m_networkManager.update();
}

void AppShell::shutdown()
{
    m_logs.shutdown();
    m_oauthManager.shutdown();
    m_webViewManager.shutdown();
    m_platformDatabase.shutdown();
}

void AppShell::render()
{
    ImGuiIO& io = ImGui::GetIO();

    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("##AnsweredRoot", nullptr,
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoNavFocus |
        ImGuiWindowFlags_NoScrollbar);

    renderSidebar();
    ImGui::SameLine();

    ImGui::BeginChild("##Content", ImVec2(0.0f, 0.0f), false);

    // Remember the content rect so hosted screens can be aligned to it
    m_contentX = ImGui::GetWindowPos().x;
    m_contentY = ImGui::GetWindowPos().y;
    m_contentW = ImGui::GetWindowSize().x;
    m_contentH = ImGui::GetWindowSize().y;

    if (m_activeSection == Section::Dashboard) {
        renderDashboard();
    } else if (m_activeSection == Section::Conversations) {
        renderConversations();
    } else if (m_activeSection == Section::Modules) {
        renderModules();
    } else {
        ImGui::TextDisabled("The selected screen is hosted in this area.");
    }

    ImGui::EndChild();
    ImGui::End();

    // WebView2 is a native child window: keep it hidden while another screen
    // is shown so it cannot cover ImGui content. This must run for Dashboard
    // too, which does not use renderActiveScreen().
    if (m_activeSection != Section::Browser) {
        m_webViewManager.setVisible(false);
    }

    // Host the selected screen window in the content area
    if (m_activeSection != Section::Dashboard &&
        m_activeSection != Section::Conversations &&
        m_activeSection != Section::Modules) {
        renderActiveScreen();
    }
}

void AppShell::renderSidebar()
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.07f, 0.07f, 0.08f, 1.00f));
    ImGui::BeginChild("##Sidebar", ImVec2(240.0f, 0.0f), false, ImGuiWindowFlags_NoScrollbar);

    ImGui::SetCursorPos(ImVec2(16.0f, 18.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ui::accentText());
    ImGui::TextUnformatted("ANSWERED");
    ImGui::PopStyleColor();

    ImGui::SetCursorPos(ImVec2(16.0f, 38.0f));
    ImGui::TextDisabled("Windows compatibility suite");

    ImGui::SetCursorPos(ImVec2(16.0f, 60.0f));
    ImGui::Separator();

    // Keep this order in sync with the Section enum
    const NavItem items[] = {
        { "Dashboard",      static_cast<int>(Section::Dashboard) },
        { "Conversations",  static_cast<int>(Section::Conversations) },
        { "Modules",        static_cast<int>(Section::Modules) },
        { "Devices",        static_cast<int>(Section::Devices) },
        { "Browser",        static_cast<int>(Section::Browser) },
        { "Settings",       static_cast<int>(Section::Settings) },
        { "About",          static_cast<int>(Section::About) },
    };

    float y = 78.0f;
    const float navHeight = ImGui::GetFrameHeight();
    for (const NavItem& item : items) {
        ImGui::SetCursorPos(ImVec2(12.0f, y));
        bool selected = (static_cast<int>(m_activeSection) == item.section);
        if (selected) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.42f, 0.38f, 1.00f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.48f, 0.43f, 1.00f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.20f, 0.54f, 0.48f, 1.00f));
        }
        if (ImGui::Button(item.label, ImVec2(216.0f, navHeight))) {
            m_activeSection = static_cast<Section>(item.section);
            Logger::get().info(std::string("Navigated to: ") + item.label);
        }
        if (selected) {
            ImGui::PopStyleColor(3);
        }
        y += navHeight + 4.0f;
    }

    float footerY = ImGui::GetWindowHeight() - 52.0f;
    if (footerY > y) {
        ImGui::SetCursorPos(ImVec2(16.0f, footerY));
        ImGui::TextDisabled("v1.0.0");
        ImGui::SetCursorPos(ImVec2(16.0f, footerY + 18.0f));
        ImGui::TextDisabled("D3D11 + Dear ImGui");
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void AppShell::renderDashboard()
{
    ImGui::TextUnformatted("Dashboard");
    ImGui::SameLine();
    ImGui::TextDisabled("- overview");
    ImGui::Separator();
    ImGui::Spacing();

    const float cardSpacing = ImGui::GetStyle().ItemSpacing.x;
    const float availableWidth = ImGui::GetContentRegionAvail().x;
    // Responsive grid: 4 cards on wide windows, fewer columns when narrow, so
    // cards are never squeezed below a readable width or clipped.
    const int columns = std::clamp(
        static_cast<int>((availableWidth + cardSpacing) / 220.0f), 1, 4);
    const float cardWidth =
        (availableWidth - cardSpacing * static_cast<float>(columns - 1)) /
        static_cast<float>(columns);
    int cardIndex = 0;

    auto statusCard = [&](const char* id, const char* label, const std::string& value,
                          const std::string& detail, const ImVec4& accent) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::cardBackground());
        ImGui::BeginChild(id, ImVec2(cardWidth, 92.0f), true);
        ImGui::TextDisabled("%s", label);
        ImGui::PushStyleColor(ImGuiCol_Text, accent);
        ImGui::TextWrapped("%s", value.c_str());
        ImGui::PopStyleColor();
        ImGui::TextWrapped("%s", detail.c_str());
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ++cardIndex;
        if ((cardIndex % columns) != 0) {
            ImGui::SameLine();
        }
    };

    std::string browserStatus = "Not configured";
    std::string browserDetail = "WebView2 not initialized";
    switch (m_webViewManager.getState()) {
    case WebViewManager::State::Ready:
        browserStatus = "Ready";
        browserDetail = "Embedded WebView2";
        break;
    case WebViewManager::State::Initializing:
        browserStatus = "Initializing";
        browserDetail = "Starting WebView2...";
        break;
    case WebViewManager::State::Failed:
        browserStatus = "Unavailable";
        browserDetail = "Runtime missing or failed";
        break;
    default:
        break;
    }

    const size_t conversationCount =
        m_conversations ? m_conversations->summaries().size() : 0u;

    statusCard("##CardApp", "APPLICATION", "Running", "D3D11 + Dear ImGui",
               ui::readyText());
    statusCard("##CardConversations", "CONVERSATIONS",
               std::to_string(conversationCount) + " saved", "Managed from Dashboard",
               ui::accentText());
    statusCard("##CardBrowser", "BROWSER", browserStatus, browserDetail,
               ui::accentText());
    statusCard("##CardModules", "MODULES", "8 areas", "Open the Modules screen",
               ui::accentText());

    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::cardBackground());
    ImGui::BeginChild("##QuickActions", ImVec2(0.0f, 132.0f), true);
    ImGui::TextUnformatted("Quick actions");
    ImGui::Separator();
    {
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float width = ImGui::GetContentRegionAvail().x;
        const int buttons = std::clamp(
            static_cast<int>((width + spacing) / 160.0f), 1, 4);
        const float buttonWidth =
            (width - spacing * static_cast<float>(buttons - 1)) /
            static_cast<float>(buttons);
        int index = 0;
        auto actionButton = [&](const char* label, Section section) {
            if (ImGui::Button(label, ImVec2(buttonWidth, 0.0f))) {
                m_activeSection = section;
            }
            ++index;
            if ((index % buttons) != 0) {
                ImGui::SameLine();
            }
        };
        actionButton("Conversations", Section::Conversations);
        actionButton("Modules", Section::Modules);
        actionButton("Browser", Section::Browser);
        actionButton("Settings", Section::Settings);
    }
    ImGui::Spacing();
    ImGui::TextWrapped(
        "System Info, Platforms, Compatibility, Processes, Windows, Network, "
        "Authentication and Logs are available under Modules.");
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void AppShell::renderModules()
{
    ImGui::TextUnformatted("Modules");
    ImGui::SameLine();
    ImGui::TextDisabled("- all feature areas");
    ImGui::Separator();
    ImGui::TextDisabled(
        "These screens were removed from the Dashboard overview only. "
        "Their modules, settings and event handlers are unchanged.");
    ImGui::Spacing();

    size_t moduleCount = 0;
    const DashboardModuleEntry* modules = dashboardModuleEntries(&moduleCount);

    // Exhaustive mapping: adding a module id without a section is a compile
    // error, never a silently missing screen.
    const auto sectionFor = [](DashboardModuleId id) -> Section {
        switch (id) {
        case DashboardModuleId::SystemInfo:     return Section::SystemInfo;
        case DashboardModuleId::Platforms:      return Section::Platforms;
        case DashboardModuleId::Compatibility:  return Section::Compatibility;
        case DashboardModuleId::Processes:      return Section::Processes;
        case DashboardModuleId::Windows:        return Section::Windows;
        case DashboardModuleId::Network:        return Section::Network;
        case DashboardModuleId::Authentication: return Section::Authentication;
        case DashboardModuleId::Logs:           return Section::Logs;
        }
        return Section::Dashboard;
    };

    if (ImGui::BeginTable("##ModulesTable", 3,
            ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
            ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Module", ImGuiTableColumnFlags_WidthStretch, 0.22f);
        ImGui::TableSetupColumn("Description", ImGuiTableColumnFlags_WidthStretch, 0.58f);
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch, 0.20f);
        ImGui::TableHeadersRow();

        for (size_t i = 0; i < moduleCount; ++i) {
            const DashboardModuleEntry& entry = modules[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(entry.name);
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", entry.description);
            ImGui::TableNextColumn();
            ImGui::PushID(entry.name);
            if (ImGui::SmallButton("Open")) {
                m_activeSection = sectionFor(entry.id);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void AppShell::renderConversations()
{
    ImGui::TextUnformatted("Conversations");
    ImGui::SameLine();
    ImGui::TextDisabled("- session management");
    ImGui::Separator();

    if (m_conversations == nullptr) {
        ImGui::TextDisabled("Conversation storage is not connected.");
        return;
    }

    std::string error;
    if (ImGui::Button("New conversation")) {
        std::string newId;
        if (m_conversations->createConversation("New Conversation", {}, {}, {},
                                                &newId, &error)) {
            m_conversations->setActiveConversation(newId, &error);
        } else if (!error.empty()) {
            m_conversationError = error;
        }
    }
    ImGui::SameLine();
    ImGui::Checkbox("Show archived", &m_showArchivedConversations);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(280.0f);
    ImGui::InputTextWithHint("##convSearch", "Search conversations...",
                            m_conversationSearch, sizeof(m_conversationSearch));

    if (!m_conversationError.empty()) {
        ImGui::TextColored(ui::errorText(), "%s", m_conversationError.c_str());
    }

    const std::string query = m_conversationSearch;
    std::vector<std::string> matches;
    if (!query.empty()) {
        matches = m_conversations->searchConversations(query, false);
    }
    const std::vector<ConversationSummary> summaries = m_conversations->summaries();
    const std::string activeId = m_conversations->activeConversationId();

    ImGui::BeginChild("##ConversationList", ImVec2(320.0f, 0.0f), true);
    for (const ConversationSummary& summary : summaries) {
        if (!m_showArchivedConversations && summary.archived) {
            continue;
        }
        if (!query.empty() &&
            std::find(matches.begin(), matches.end(), summary.id) == matches.end()) {
            continue;
        }
        std::string title = summary.title.empty() ? "(untitled)" : summary.title;
        if (summary.pinned) {
            title = "* " + title;
        }
        if (summary.archived) {
            title = "(archived) " + title;
        }
        ImGui::PushID(summary.id.c_str());
        if (ImGui::Selectable(title.c_str(), summary.id == activeId)) {
            m_conversations->setActiveConversation(summary.id, &error);
            if (!error.empty()) {
                m_conversationError = error;
            }
        }
        if (ImGui::BeginPopupContextItem("##convContext")) {
            if (ImGui::MenuItem("Rename")) {
                m_conversationRenameId = summary.id;
                strncpy_s(m_conversationRename, summary.title.c_str(), _TRUNCATE);
            }
            if (ImGui::MenuItem(summary.pinned ? "Unpin" : "Pin")) {
                m_conversations->setPinned(summary.id, !summary.pinned, &error);
            }
            if (ImGui::MenuItem(summary.archived ? "Unarchive" : "Archive")) {
                m_conversations->setArchived(summary.id, !summary.archived, &error);
            }
            ImGui::Separator();
            ImGui::BeginDisabled(summaries.size() <= 1);
            if (ImGui::MenuItem("Delete")) {
                m_conversationDeleteId = summary.id;
                m_conversationDeleteTitle = summary.title;
                m_openConversationDelete = true;
            }
            ImGui::EndDisabled();
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    if (summaries.empty()) {
        ImGui::TextDisabled("No conversations yet.");
    }
    ImGui::EndChild();

    ImGui::SameLine();

    ImGui::BeginChild("##ConversationDetail", ImVec2(0.0f, 0.0f), true);
    const std::optional<ai::Conversation> active =
        m_conversations->activeConversation();
    if (!active) {
        ImGui::TextDisabled("No conversation selected.");
    } else {
        ImGui::TextUnformatted(active->title.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("(%d messages)", static_cast<int>(active->messages.size()));
        ImGui::Separator();

        if (ImGui::Button("Clear messages")) {
            if (!m_conversations->clearConversation(active->id, &error) &&
                !error.empty()) {
                m_conversationError = error;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Export...")) {
            const std::string stem = ConversationExporter::safeFilenameStem(active->title);
            const std::string path = saveConversationDialog(m_hwnd, stem + ".md");
            if (!path.empty()) {
                std::string exportError;
                if (!ConversationExporter::exportConversation(
                        active.value(), path, {}, &exportError)) {
                    m_conversationError = exportError;
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Copy")) {
            std::string text;
            for (const ai::ChatMessage& message : active->messages) {
                const char* role = message.role == ai::Role::User ? "User"
                    : message.role == ai::Role::Assistant ? "Assistant" : "System";
                if (!text.empty()) {
                    text += "\n\n";
                }
                text += std::string("[") + role + "]\n" + message.content;
            }
            ImGui::SetClipboardText(text.c_str());
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(summaries.size() <= 1);
        if (ImGui::Button("Delete")) {
            m_conversationDeleteId = active->id;
            m_conversationDeleteTitle = active->title;
            m_openConversationDelete = true;
        }
        ImGui::EndDisabled();

        if (m_conversationRenameId == active->id) {
            ImGui::SetNextItemWidth(280.0f);
            const bool entered = ImGui::InputText(
                "##renameConversation", m_conversationRename,
                sizeof(m_conversationRename), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            if (ImGui::Button("Save") || entered) {
                if (!m_conversations->renameConversation(
                        active->id, m_conversationRename, &error) &&
                    !error.empty()) {
                    m_conversationError = error;
                }
                m_conversationRenameId.clear();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                m_conversationRenameId.clear();
            }
        } else {
            if (ImGui::Button("Rename")) {
                m_conversationRenameId = active->id;
                strncpy_s(m_conversationRename, active->title.c_str(), _TRUNCATE);
            }
            ImGui::SameLine();
            if (ImGui::Button(active->pinned ? "Unpin" : "Pin")) {
                m_conversations->setPinned(active->id, !active->pinned, &error);
            }
            ImGui::SameLine();
            if (ImGui::Button(active->archived ? "Unarchive" : "Archive")) {
                m_conversations->setArchived(active->id, !active->archived, &error);
            }
        }

        ImGui::Separator();
        ImGui::BeginChild("##ConversationTranscript", ImVec2(0.0f, 0.0f), false);
        for (const ai::ChatMessage& message : active->messages) {
            const char* role = message.role == ai::Role::User ? "You"
                : message.role == ai::Role::Assistant ? "Assistant" : "System";
            ImGui::TextColored(
                message.role == ai::Role::User ? ui::accentText() : ui::readyText(),
                "%s", role);
            ImGui::TextWrapped("%s", message.content.c_str());
            ImGui::Separator();
        }
        if (active->messages.empty()) {
            ImGui::TextDisabled("No messages in this conversation.");
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();

    // Delete confirmation (never deletes silently).
    if (m_openConversationDelete) {
        ImGui::OpenPopup("Delete conversation?");
        m_openConversationDelete = false;
    }
    if (ImGui::BeginPopupModal("Delete conversation?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(("Delete \"" + m_conversationDeleteTitle + "\"?").c_str());
        ImGui::TextDisabled("This cannot be undone.");
        ImGui::Separator();
        if (ImGui::Button("Delete", ImVec2(100.0f, 0.0f))) {
            if (!m_conversations->deleteConversation(m_conversationDeleteId, &error) &&
                !error.empty()) {
                m_conversationError = error;
            }
            m_conversationDeleteId.clear();
            m_conversationDeleteTitle.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

const char* AppShell::activeScreenTitle() const
{    switch (m_activeSection) {
        case Section::SystemInfo:     return "System Information";
        case Section::Platforms:      return "Platform Registry";
        case Section::Compatibility:  return "Compatibility Scanner";
        case Section::Processes:      return "Process Explorer";
        case Section::Windows:        return "Window Explorer";
        case Section::Devices:        return "Device Monitor";
        case Section::Network:        return "Network Monitor";
        case Section::Browser:        return "WebView2 Browser";
        case Section::Authentication: return "Authentication";
        case Section::Settings:       return "Settings";
        case Section::Logs:           return "Logs";
        case Section::About:          return "About Answered";
        default:                      return nullptr;
    }
}

void AppShell::renderActiveScreen()
{
    switch (m_activeSection) {
        case Section::SystemInfo:     m_systemInfoUI.render(m_systemInfo); break;
        case Section::Platforms:      m_platformRegistry.render(m_platformDatabase); break;
        case Section::Compatibility:  m_compatibilityScanner.render(m_compatibilityEngine, m_platformDatabase); break;
        case Section::Processes:      m_processExplorerUI.render(m_processExplorer); break;
        case Section::Windows:        m_windowExplorerUI.render(m_windowEnumerator); break;
        case Section::Devices:        m_deviceMonitorUI.render(m_deviceMonitor); break;
        case Section::Network:        m_networkMonitorUI.render(m_networkManager); break;
        case Section::Browser:        m_browserUI.render(m_webViewManager); break;
        case Section::Authentication: m_authentication.render(m_supabaseClient, m_oauthManager); break;
        case Section::Settings:       m_settingsUI.render(ConfigManager::get()); break;
        case Section::Logs:           m_logs.render(); break;
        case Section::About:          m_about.render(); break;
        default:                      return;
    }

    const char* title = activeScreenTitle();
    if (title != nullptr) {
        ImGui::SetWindowPos(title, ImVec2(m_contentX, m_contentY));
        ImGui::SetWindowSize(title, ImVec2(m_contentW, m_contentH));
    }
}

} // namespace answered