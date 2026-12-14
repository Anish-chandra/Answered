#include "pch.h"
#include "ui/WindowExplorerUI.h"

#include <imgui.h>
#include <string>

#include "core/Utf8.h"

namespace answered {

void WindowExplorerUI::render(WindowEnumerator& enumerator)
{
    ImGui::SetNextWindowSize(ImVec2(0, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Window Explorer", nullptr, 
        ImGuiWindowFlags_None);

    // Search bar
    static char searchTerm[256] = "";
    ImGui::SetCursorPos(ImVec2(10, 10));
    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##win_search", "Search windows...", searchTerm, sizeof(searchTerm));

    // Refresh button
    ImGui::SetCursorPos(ImVec2(220, 10));
    if (ImGui::Button("Refresh")) {
        enumerator.refresh();
    }

    // Window list
    ImGui::SetCursorPos(ImVec2(10, 40));
    ImGui::BeginChild("win_list", ImVec2(0, 500), true);

    auto windows = enumerator.searchWindows(answered::from_utf8(searchTerm));
    for (const auto& win : windows) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.15f, 0.18f, 1.0f));
        // Convert window title to narrow UTF-8 for ImGui Button with unique ID
        std::string title_label = answered::to_utf8(win.m_title) + "##" + std::to_string(win.m_pid);
        ImGui::Button(title_label.c_str());
        ImGui::SameLine();
        // Convert visibility string to narrow for ImGui Text
        std::string visible_str = win.m_isVisible ? "Yes" : "No";
        ImGui::Text("Visible: %s", visible_str.c_str());
        ImGui::SameLine();
        // Convert child string to narrow for ImGui Text
        std::string child_str = win.m_isChild ? "Yes" : "No";
        ImGui::Text("Child: %s", child_str.c_str());
        ImGui::PopStyleColor();
    }

    ImGui::EndChild();

    ImGui::End();
}

} // namespace answered
