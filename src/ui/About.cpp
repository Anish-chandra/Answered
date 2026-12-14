#include "pch.h"
#include "ui/About.h"

#include <imgui.h>

namespace answered {



void About::render()
{
    ImGui::SetNextWindowSize(ImVec2(400, 300), ImGuiCond_FirstUseEver);
    ImGui::Begin("About Answered", nullptr, 
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse);

    // Application info
    ImGui::SetCursorPos(ImVec2(150, 20));
    ImGui::TextColored(ImVec4(0.0f, 0.8f, 0.6f, 1.0f), "Answered");

    ImGui::SetCursorPos(ImVec2(150, 50));
    ImGui::Text("Native Windows Desktop Application");

    ImGui::SetCursorPos(ImVec2(150, 70));
    ImGui::Text("Version 1.0.0");

    // Separator
    ImGui::Separator();

    // Technology stack
    ImGui::Text("Technologies:");
    ImGui::Indent();
    ImGui::BulletText("C++ (MSVC)");
    ImGui::BulletText("Win32 API");
    ImGui::BulletText("Dear ImGui");
    ImGui::BulletText("DirectX 11");
    ImGui::BulletText("Microsoft WebView2");
    ImGui::BulletText("nlohmann/json");
    ImGui::BulletText("CMake / Visual Studio");
    ImGui::Unindent();

    // Separator
    ImGui::Separator();

    // Copyright
    ImGui::Text("(c) 2026 Answered. All rights reserved.");

    ImGui::End();
}

} // namespace answered
