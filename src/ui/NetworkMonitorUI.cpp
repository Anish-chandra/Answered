#include "pch.h"
#include "ui/NetworkMonitorUI.h"

#include <imgui.h>
#include <string>

#include "core/Utf8.h"

namespace answered {

void NetworkMonitorUI::render(NetworkManager& network)
{
    ImGui::SetNextWindowSize(ImVec2(0, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Network Monitor", nullptr, 
        ImGuiWindowFlags_None);

    // Update network info
    network.update();

    // Local IP
    ImGui::SetCursorPos(ImVec2(10, 10));
    ImGui::Text("Local IP: %s", answered::to_utf8(network.getLocalIP()).c_str());

    // Gateway
    ImGui::SetCursorPos(ImVec2(10, 40));
    ImGui::Text("Gateway: %s", answered::to_utf8(network.getGateway()).c_str());

    // DNS
    ImGui::SetCursorPos(ImVec2(10, 70));
    ImGui::Text("DNS: %s", answered::to_utf8(network.getDNS()).c_str());

    // Adapter list
    ImGui::SetCursorPos(ImVec2(10, 100));
    ImGui::Text("Network Adapters:");
    ImGui::SetCursorPos(ImVec2(10, 130));
    ImGui::BeginChild("adapter_list", ImVec2(0, 300), true);

    auto adapters = network.getAdapters();
    for (const auto& adapter : adapters) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.15f, 0.18f, 1.0f));
        std::string adapterLabel = answered::to_utf8(adapter.name) + "##" + answered::to_utf8(adapter.description);
        ImGui::Button(adapterLabel.c_str());
        ImGui::SameLine();
        if (!adapter.m_ipAddresses.empty()) {
            ImGui::Text("IP: %s", answered::to_utf8(adapter.m_ipAddresses[0]).c_str());
        }
        ImGui::PopStyleColor();
    }

    ImGui::EndChild();

    ImGui::End();
}

} // namespace answered
