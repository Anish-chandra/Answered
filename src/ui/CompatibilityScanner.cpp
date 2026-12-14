#include "pch.h"
#include "ui/CompatibilityScanner.h"

#include <imgui.h>
#include <string>

#include "core/Utf8.h"

namespace answered {

void CompatibilityScanner::render(CompatibilityEngine& engine, PlatformDatabase& db)
{
    ImGui::SetNextWindowSize(ImVec2(0, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Compatibility Scanner", nullptr, 
        ImGuiWindowFlags_None);

    // Platform selection
    static char platformId[256] = "";
    static char windowsVersion[128] = "";
    static int ramGB = 8;
    static std::wstring cpuArch = L"x64";
    static char gpuName[256] = "";

    ImGui::SetCursorPos(ImVec2(10, 10));
    ImGui::Text("Platform Database Search");
    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##platform", "Platform ID or name...", platformId, sizeof(platformId));

    ImGui::SetCursorPos(ImVec2(10, 40));
    ImGui::Text("Windows Version");
    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##windows", "e.g. Windows 10/11", windowsVersion, sizeof(windowsVersion));

    ImGui::SetCursorPos(ImVec2(10, 70));
    ImGui::Text("RAM (GB)");
    ImGui::SetNextItemWidth(200);
    ImGui::DragInt("##ram", &ramGB, 0.5f, 1, 64);

    ImGui::SetCursorPos(ImVec2(10, 100));
    ImGui::Text("CPU Architecture");
    ImGui::SetNextItemWidth(200);
    // Convert CPU architecture to narrow for BeginCombo/Selectable labels
    std::string cpu_arch_narrow = answered::to_utf8(cpuArch);
    if (ImGui::BeginCombo("##cpu", cpu_arch_narrow.c_str())) {
        if (ImGui::Selectable("x64", cpuArch == L"x64")) cpuArch = L"x64";
        if (ImGui::Selectable("x86", cpuArch == L"x86")) cpuArch = L"x86";
        if (ImGui::Selectable("ARM", cpuArch == L"ARM")) cpuArch = L"ARM";
        ImGui::EndCombo();
    }

    ImGui::SetCursorPos(ImVec2(10, 130));
    ImGui::Text("GPU Name");
    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##gpu", "e.g. Nvidia RTX 3060", gpuName, sizeof(gpuName));

    // Run compatibility check
    ImGui::SetCursorPos(ImVec2(10, 170));
    if (ImGui::Button("Scan Compatibility")) {
        // Get the platform entry
        auto platforms = db.searchPlatforms(answered::from_utf8(platformId));
        if (!platforms.empty()) {
            CompatibilityResult result = engine.checkCompatibility(
                platforms[0], answered::from_utf8(windowsVersion), ramGB, cpuArch, answered::from_utf8(gpuName));

            // Display results
            ImGui::SetCursorPos(ImVec2(10, 200));
            // Convert platform name to narrow for ImGui Text
            std::string platform_name = answered::to_utf8(platforms[0].m_name);
            ImGui::Text("Compatibility Results for: %s", platform_name.c_str());

            if (result.m_pass) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.2f, 0.8f, 0.4f, 1.0f));
                ImGui::Text("Result: PASS");
                ImGui::PopStyleColor();
            } else if (result.m_fail) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.3f, 0.3f, 1.0f));
                ImGui::Text("Result: FAIL");
                ImGui::PopStyleColor();
            } else if (result.m_unknown) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.8f, 0.2f, 1.0f));
                ImGui::Text("Result: UNKNOWN");
                ImGui::PopStyleColor();
            }

            ImGui::Indent();
            // Convert diagnostics to narrow string for ImGui Text
            std::string diagnostics = answered::to_utf8(result.m_diagnostics);
            ImGui::Text("Diagnostics: %s", diagnostics.c_str());
            ImGui::Unindent();
        } else {
            ImGui::Text("Platform not found: %s", platformId);
        }
    }

    ImGui::End();
}

} // namespace answered
