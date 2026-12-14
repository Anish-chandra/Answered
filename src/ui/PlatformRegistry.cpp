#include "pch.h"
#include "ui/PlatformRegistry.h"

#include <imgui.h>
#include <string>

#include "core/Utf8.h"

namespace answered {



void PlatformRegistry::render(PlatformDatabase& db)
{
    ImGui::SetNextWindowSize(ImVec2(0, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Platform Registry", nullptr, 
        ImGuiWindowFlags_None);

    // Search bar
    static char searchTerm[256] = "";
    ImGui::SetCursorPos(ImVec2(10, 10));
    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##search", "Search platforms...", searchTerm, sizeof(searchTerm));

    // Platform count
    ImGui::SetCursorPos(ImVec2(10, 40));
    ImGui::Text("Total platforms: %zu", db.getEntryCount());
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) {
        db.refresh();
    }

    // Platform list
    ImGui::SetCursorPos(ImVec2(10, 60));
    ImGui::BeginChild("platform_list", ImVec2(0, 500), true);

    auto platforms = db.searchPlatforms(answered::from_utf8(searchTerm));
    for (const auto& platform : platforms) {
        // Card style
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.15f, 0.18f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.2f, 0.25f, 1.0f));
        
        // Convert platform name and ID to narrow UTF-8 for ImGui Button
        std::string name_label = answered::to_utf8(platform.m_name) + "##" + answered::to_utf8(platform.m_id);
        ImGui::Button(name_label.c_str());
        
        ImGui::SameLine();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4);
        // Convert platform ID to narrow for ImGui Text
        std::string id_label = answered::to_utf8(platform.m_id);
        ImGui::Text("ID: %s", id_label.c_str());
        // Convert category to narrow for ImGui Text
        std::string category_label = answered::to_utf8(platform.m_category);
        ImGui::Text("Category: %s", category_label.c_str());
        
        ImGui::PopStyleColor(2);
        ImGui::Separator();
    }

    ImGui::EndChild();

    ImGui::End();
}

} // namespace answered
