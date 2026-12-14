#include "pch.h"
#include "ui/BrowserUI.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Utf8.h"

namespace answered {

namespace {

const ImVec4 kStatusReady = ImVec4(0.45f, 0.85f, 0.60f, 1.0f);
const ImVec4 kStatusBusy = ImVec4(0.95f, 0.78f, 0.35f, 1.0f);
const ImVec4 kStatusError = ImVec4(0.95f, 0.45f, 0.45f, 1.0f);

void centeredText(const char* text, const ImVec4& color)
{
    const float width = ImGui::CalcTextSize(text).x;
    const float available = ImGui::GetContentRegionAvail().x;
    if (available > width) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (available - width) * 0.5f);
    }
    ImGui::TextColored(color, "%s", text);
}

} // namespace

void BrowserUI::render(WebViewManager& browser)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::SetNextWindowSize(ImVec2(0.0f, 0.0f), ImGuiCond_FirstUseEver);
    ImGui::Begin("WebView2 Browser", nullptr,
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();

    const bool ready = browser.isInitialized();

    // Keep the address bar in sync with the page, including redirects.
    const std::wstring currentUrl = browser.getCurrentURL();
    if (currentUrl != m_lastKnownUrl) {
        m_lastKnownUrl = currentUrl;
        if (!currentUrl.empty() && currentUrl != L"about:blank") {
            const std::string utf8 = answered::to_utf8(currentUrl);
            std::snprintf(m_addressBuffer, sizeof(m_addressBuffer), "%s", utf8.c_str());
        }
    }

    ImGui::BeginDisabled(!ready || !browser.canGoBack());
    if (ImGui::Button("Back")) {
        browser.goBack();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::BeginDisabled(!ready || !browser.canGoForward());
    if (ImGui::Button("Forward")) {
        browser.goForward();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::BeginDisabled(!ready);
    if (ImGui::Button("Reload")) {
        browser.reload();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::BeginDisabled(!ready || !browser.isLoading());
    if (ImGui::Button("Stop")) {
        browser.stop();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    const ImGuiStyle& style = ImGui::GetStyle();
    const float goWidth = ImGui::CalcTextSize("Go").x + style.FramePadding.x * 2.0f;
    float inputWidth = ImGui::GetContentRegionAvail().x - goWidth - style.ItemSpacing.x;
    inputWidth = std::max(inputWidth, 160.0f);
    ImGui::SetNextItemWidth(inputWidth);

    if (m_focusAddressBar) {
        ImGui::SetKeyboardFocusHere();
        m_focusAddressBar = false;
    }

    const bool submittedWithEnter = ImGui::InputTextWithHint(
        "##address",
        "Enter an http:// or https:// address",
        m_addressBuffer,
        sizeof(m_addressBuffer),
        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);

    ImGui::SameLine();
    const bool submittedWithButton = ImGui::Button("Go");

    if (submittedWithEnter || submittedWithButton) {
        submitAddress(browser);
    }

    // Status line
    const WebViewManager::State state = browser.getState();
    ImVec4 statusColor = kStatusReady;
    if (state == WebViewManager::State::Initializing) {
        statusColor = kStatusBusy;
    } else if (state == WebViewManager::State::Failed) {
        statusColor = kStatusError;
    }

    ImGui::TextDisabled("WebView2:");
    ImGui::SameLine();
    ImGui::TextColored(statusColor, "%s",
        answered::to_utf8(browser.getStatusMessage()).c_str());

    if (state == WebViewManager::State::Ready &&
        !browser.getRuntimeVersion().empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("(Runtime %s)",
            answered::to_utf8(browser.getRuntimeVersion()).c_str());
    }

    if (browser.isLoading()) {
        ImGui::SameLine();
        ImGui::ProgressBar(-1.0f * static_cast<float>(ImGui::GetTime()),
            ImVec2(140.0f, 0.0f), "Loading...");
    }

    const std::wstring displayUrl = browser.getCurrentURL();
    ImGui::TextDisabled("Current: %s",
        (displayUrl.empty() || displayUrl == L"about:blank")
            ? "(none)"
            : answered::to_utf8(displayUrl).c_str());

    const std::wstring lastError = browser.getLastError();
    if (!lastError.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, kStatusError);
        ImGui::TextWrapped("%s", answered::to_utf8(lastError).c_str());
        ImGui::PopStyleColor();
    }

    // The remaining window area is occupied by the WebView2 child window when
    // the controller is ready. When it is not, the same area shows status.
    const ImVec2 areaPosition = ImGui::GetCursorScreenPos();
    ImVec2 areaSize = ImGui::GetContentRegionAvail();
    areaSize.x = std::max(areaSize.x, 0.0f);
    areaSize.y = std::max(areaSize.y, 0.0f);

    if (ready && areaSize.x >= 1.0f && areaSize.y >= 1.0f) {
        browser.setBounds(
            static_cast<int>(std::lround(areaPosition.x)),
            static_cast<int>(std::lround(areaPosition.y)),
            static_cast<int>(std::lround(areaSize.x)),
            static_cast<int>(std::lround(areaSize.y)));
        browser.setVisible(true);
    } else {
        browser.setVisible(false);

        ImGui::BeginChild("##BrowserStatus", ImVec2(0.0f, 0.0f), true);
        const float spacer = std::max(ImGui::GetContentRegionAvail().y * 0.30f, 0.0f);
        ImGui::Dummy(ImVec2(0.0f, spacer));

        if (state == WebViewManager::State::Failed) {
            centeredText("WebView2 is unavailable", kStatusError);
        } else if (state == WebViewManager::State::Initializing) {
            centeredText("Starting the embedded browser...", kStatusBusy);
        } else {
            centeredText("Embedded WebView2 browser", kStatusReady);
        }

        ImGui::Dummy(ImVec2(0.0f, 12.0f));
        ImGui::TextWrapped("%s",
            answered::to_utf8(browser.getLastError().empty()
                ? browser.getStatusMessage()
                : browser.getLastError()).c_str());

        if (state == WebViewManager::State::Failed) {
            ImGui::Spacing();
            ImGui::TextDisabled(
                "The browser will become available after the Microsoft Edge WebView2 "
                "Runtime is installed and Answered is restarted.");
        }

        ImGui::EndChild();
    }

    ImGui::End();
}

bool BrowserUI::submitAddress(WebViewManager& browser)
{
    const std::wstring url = answered::from_utf8(m_addressBuffer);
    return browser.navigate(url);
}

} // namespace answered
