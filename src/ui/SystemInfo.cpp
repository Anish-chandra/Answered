#include "pch.h"
#include "ui/SystemInfo.h"

#include <imgui.h>
#include <windows.h>
#include <versionhelpers.h>

#include "core/Utf8.h"

namespace answered {

void SystemInfoUI::render(SystemInfo& info)
{
    ImGui::SetNextWindowSize(ImVec2(0, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("System Information", nullptr, 
        ImGuiWindowFlags_None);

    // Update info
    info.update();

    // Windows version
    ImGui::SetCursorPos(ImVec2(10, 10));
    ImGui::Text("Windows Version: %s", answered::to_utf8(info.getWindowsVersion()).c_str());
    ImGui::SetCursorPos(ImVec2(10, 32));
    ImGui::Text("Build: %s", answered::to_utf8(info.getWindowsBuild()).c_str());
    ImGui::SetCursorPos(ImVec2(10, 54));
    ImGui::Text("Architecture: %s", answered::to_utf8(info.getWindowsArch()).c_str());

    // CPU info
    ImGui::SetCursorPos(ImVec2(10, 76));
    ImGui::Text("CPU Model: %s", answered::to_utf8(info.getCPUModel()).c_str());
    ImGui::SetCursorPos(ImVec2(10, 98));
    ImGui::Text("CPU Arch: %s", answered::to_utf8(info.getCPUArch()).c_str());

    // RAM info
    ImGui::SetCursorPos(ImVec2(10, 120));
    ImGui::Text("Total RAM: %s GB", answered::to_utf8(info.getTotalRAM()).c_str());
    ImGui::SetCursorPos(ImVec2(10, 142));
    ImGui::Text("Available RAM: %s GB", answered::to_utf8(info.getAvailableRAM()).c_str());

    // GPU info
    ImGui::SetCursorPos(ImVec2(10, 164));
    ImGui::Text("GPU: %s", answered::to_utf8(info.getGPUName()).c_str());
    ImGui::SetCursorPos(ImVec2(10, 186));
    ImGui::Text("DirectX: %s", answered::to_utf8(info.getDirectXCapabilities()).c_str());

    // Display resolution
    ImGui::SetCursorPos(ImVec2(10, 208));
    ImGui::Text("Display Resolution: %s", answered::to_utf8(info.getDisplayResolution()).c_str());

    // System uptime
    ImGui::SetCursorPos(ImVec2(10, 230));
    ImGui::Text("System Uptime: %s", answered::to_utf8(info.getSystemUptime()).c_str());

    ImGui::End();
}

} // namespace answered