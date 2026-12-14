#include "pch.h"
#include "ui/Dashboard.h"

#include <imgui.h>
#include <windows.h>
#include <versionhelpers.h>
#include <string>

#include "core/Utf8.h"

namespace answered {


void Dashboard::render()
{
    // Dashboard header
    ImGui::SetNextWindowSize(ImVec2(0, 80), ImGuiCond_FirstUseEver);
    ImGui::Begin("Dashboard", nullptr, 
        ImGuiWindowFlags_NoResize | 
        ImGuiWindowFlags_NoMove | 
        ImGuiWindowFlags_NoTitleBar);

    // Dark theme styling
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.12f, 0.12f, 0.14f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));

    // Application name - convert wide string to UTF-8 for ImGui
    std::string appName = "Answered";
    ImGui::TextColored(ImVec4(0.0f, 0.8f, 0.6f, 1.0f), "%s", appName.c_str());

    ImGui::SetCursorPos(ImVec2(20, 40));

    // Windows version info
    OSVERSIONINFOW osvi{};
    osvi.dwOSVersionInfoSize = sizeof(osvi);
    GetVersionExW(&osvi);
    std::wstring windowsVersion = L"Windows " + std::to_wstring(osvi.dwMajorVersion);
    // Convert Windows version string to UTF-8 for ImGui Text
    std::string windowsVersionNarrow = answered::to_utf8(windowsVersion);
    ImGui::Text("System: %s", windowsVersionNarrow.c_str());

    ImGui::SetCursorPos(ImVec2(20, 60));
    ImGui::Text("Version: 1.0.0");

    ImGui::PopStyleColor(2);
    ImGui::End();
}


} // namespace answered