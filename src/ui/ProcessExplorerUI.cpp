#include "pch.h"
#include "ui/ProcessExplorerUI.h"

#include <imgui.h>
#include <string>

#include "core/Utf8.h"

namespace answered {

void ProcessExplorerUI::render(ProcessExplorer& explorer)
{
    ImGui::SetNextWindowSize(ImVec2(0, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Process Explorer", nullptr, 
        ImGuiWindowFlags_None);

    // Search bar
    static char searchTerm[256] = "";
    ImGui::SetCursorPos(ImVec2(10, 10));
    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##proc_search", "Search processes...", searchTerm, sizeof(searchTerm));

    // Refresh button
    ImGui::SetCursorPos(ImVec2(220, 10));
    if (ImGui::Button("Refresh")) {
        explorer.refresh();
    }

    // Process list
    ImGui::SetCursorPos(ImVec2(10, 40));
    ImGui::BeginChild("proc_list", ImVec2(0, 500), true);

    auto processes = explorer.searchProcesses(answered::from_utf8(searchTerm));
    for (const auto& proc : processes) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.15f, 0.18f, 1.0f));
        std::string nameLabel = answered::to_utf8(proc.m_name) + "##" + std::to_string(proc.m_pid);
        ImGui::Button(nameLabel.c_str());
        ImGui::SameLine();
        ImGui::Text("PPID: %d", proc.m_ppid);
        if (!proc.m_exePath[0]) {
            ImGui::SameLine();
            ImGui::Text("Path: unavailable");
        } else {
            ImGui::SameLine();
            ImGui::Text("Path: %s", answered::to_utf8(proc.m_exePath).c_str());
        }
        ImGui::PopStyleColor();
    }

    ImGui::EndChild();

    ImGui::End();
}

} // namespace answered
