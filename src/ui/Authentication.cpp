#include "pch.h"
#include "ui/Authentication.h"

#include <imgui.h>
#include <string>

#include "core/Utf8.h"

namespace answered {

void Authentication::render(SupabaseClient& supabase, OAuthManager& oauth)
{
    ImGui::SetNextWindowSize(ImVec2(0, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Authentication", nullptr, 
        ImGuiWindowFlags_None);

    // Supabase section
    ImGui::SetCursorPos(ImVec2(10, 10));
    ImGui::Text("Supabase Authentication");
    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##supabase_key", "Anon Key", m_supabaseKey, sizeof(m_supabaseKey));
    if (ImGui::Button("Set Anon Key")) {
        if (m_supabaseKey[0] != '\0') {
            supabase.initialize(answered::from_utf8(m_supabaseKey), L"projid");
        }
    }

    // OAuth section
    ImGui::SetCursorPos(ImVec2(10, 50));
    ImGui::Text("OAuth Authorization");
    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##client_id", "Client ID", m_clientId, sizeof(m_clientId));
    ImGui::SetNextItemWidth(200);
    ImGui::InputTextWithHint("##redirect_uri", "Redirect URI", m_redirectUri, sizeof(m_redirectUri));
    
    if (ImGui::Button("Start OAuth")) {
        if (m_clientId[0] != '\0' && m_redirectUri[0] != '\0') {
            // Client ID and redirect URI are wide strings for the OAuth flow
            oauth.startFlow(L"openai", answered::from_utf8(m_clientId), answered::from_utf8(m_redirectUri));
        }
    }

    // PKCE info
    ImGui::SetCursorPos(ImVec2(10, 100));
    // Convert PKCE challenge to narrow string for display
    std::string pkce_challenge = answered::to_utf8(oauth.getPKCEChallenge());
    ImGui::Text("PKCE Challenge: %s", pkce_challenge.c_str());
    ImGui::SameLine();
    if (ImGui::Button("Generate PKCE")) {
        auto pkce = oauth.generatePKCE();
        // Store for later use
        (void)pkce;
    }

    ImGui::End();
}

} // namespace answered
