#include "pch.h"
#include "ui/DeviceMonitorUI.h"

#include <imgui.h>
#include <string>

#include "core/Utf8.h"

namespace answered {

void DeviceMonitorUI::render(DeviceMonitor& monitor)
{
    ImGui::SetNextWindowSize(ImVec2(0, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Device Monitor", nullptr, 
        ImGuiWindowFlags_None);

    // Update device list
    monitor.update();

    // Device list
    ImGui::SetCursorPos(ImVec2(10, 10));
    ImGui::BeginChild("dev_list", ImVec2(0, 500), true);

    auto devices = monitor.getDevices();
    for (const auto& dev : devices) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.15f, 0.18f, 1.0f));
        std::wstring typeStr = (dev.type == DeviceType::Camera) ? L"Camera" : L"Microphone";
        auto label = answered::to_utf8(dev.name) + "##" + answered::to_utf8(typeStr);
        ImGui::Button(label.c_str());
        ImGui::SameLine();
        ImGui::Text("Type: %s", label.c_str());
        ImGui::PopStyleColor();
    }

    ImGui::EndChild();

    // Buttons at bottom
    ImGui::SetCursorPos(ImVec2(10, 520));
    if (ImGui::Button("Refresh")) {
        monitor.refresh();
    }

    ImGui::End();
}

} // namespace answered
