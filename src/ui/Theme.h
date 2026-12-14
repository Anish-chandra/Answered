#pragma once

#include <imgui.h>

// Shared Answered palette. The Dashboard and the floating Assistant use
// separate ImGui contexts but the same theme, so both call
// answered::ui::applyAnsweredStyle().
//
// The legacy colour constants below are the dark-mode values kept for
// compatibility. UI code that must stay readable in both themes uses the
// mode-aware accessors in answered::ui (accentText(), errorText(), ...).

static const ImVec4 kAccent = {0.30f, 0.80f, 0.68f, 1.00f};
static const ImVec4 kReady = {0.45f, 0.85f, 0.60f, 1.00f};
static const ImVec4 kPartial = {0.95f, 0.78f, 0.35f, 1.00f};
static const ImVec4 kNotConfigured = {0.62f, 0.62f, 0.68f, 1.00f};
static const ImVec4 kError = {0.95f, 0.45f, 0.45f, 1.00f};

namespace answered::ui {

// The application theme is global (one theme for both windows); the active
// mode is set by applyAnsweredStyle().
inline bool& lightModeState()
{
    static bool light = false;
    return light;
}

inline bool isLightTheme()
{
    return lightModeState();
}

inline ImVec4 accentText()
{
    return isLightTheme() ? ImVec4(0.05f, 0.45f, 0.38f, 1.0f)
                          : ImVec4(0.30f, 0.80f, 0.68f, 1.0f);
}

inline ImVec4 readyText()
{
    return isLightTheme() ? ImVec4(0.10f, 0.50f, 0.25f, 1.0f)
                          : ImVec4(0.45f, 0.85f, 0.60f, 1.0f);
}

inline ImVec4 partialText()
{
    return isLightTheme() ? ImVec4(0.60f, 0.42f, 0.02f, 1.0f)
                          : ImVec4(0.95f, 0.78f, 0.35f, 1.0f);
}

inline ImVec4 mutedText()
{
    return isLightTheme() ? ImVec4(0.40f, 0.40f, 0.45f, 1.0f)
                          : ImVec4(0.62f, 0.62f, 0.68f, 1.0f);
}

inline ImVec4 errorText()
{
    return isLightTheme() ? ImVec4(0.72f, 0.10f, 0.10f, 1.0f)
                          : ImVec4(0.95f, 0.45f, 0.45f, 1.0f);
}

// Background of raised cards/panels inside a window.
inline ImVec4 cardBackground()
{
    return isLightTheme() ? ImVec4(0.89f, 0.89f, 0.91f, 1.0f)
                          : ImVec4(0.11f, 0.11f, 0.13f, 1.0f);
}

// Background of the chat transcript area.
inline ImVec4 conversationBackground()
{
    return isLightTheme() ? ImVec4(0.93f, 0.93f, 0.95f, 1.0f)
                          : ImVec4(0.06f, 0.06f, 0.07f, 1.0f);
}

// Applies the Answered ImGui style to the *current* ImGui context.
// Callers are responsible for selecting the right context first.
//
// `uiScale` is the application-level UI scale (Phase 9F-E, persisted as
// "ui_scale", supported range [0.5, 2.0]). It scales style metrics and the
// font global scale. It is intentionally separate from Windows DPI awareness,
// which is handled by the renderer backends (framebuffer scale) - the same
// factor is never applied twice.
//
// Every style value is assigned absolutely on each call before scaling, so
// calling this repeatedly with different scales never compounds.
inline void applyAnsweredStyle(bool lightMode = false, float uiScale = 1.0f)
{
    lightModeState() = lightMode;

    uiScale = uiScale < 0.5f ? 0.5f : (uiScale > 2.0f ? 2.0f : uiScale);

    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowPadding = ImVec2(16.0f, 16.0f);
    style.FramePadding = ImVec2(10.0f, 6.0f);
    style.ItemSpacing = ImVec2(10.0f, 10.0f);
    style.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
    style.WindowRounding = 8.0f;
    style.ChildRounding = 8.0f;
    style.FrameRounding = 6.0f;
    style.GrabRounding = 6.0f;
    style.PopupRounding = 6.0f;
    style.ScrollbarRounding = 6.0f;
    style.TabRounding = 6.0f;
    style.ScrollbarSize = 12.0f;
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;

    ImVec4* colors = style.Colors;
    const ImVec4 accent = accentText();

    if (lightMode) {
        colors[ImGuiCol_Text] = ImVec4(0.10f, 0.10f, 0.12f, 1.00f);
        colors[ImGuiCol_TextDisabled] = ImVec4(0.42f, 0.42f, 0.46f, 1.00f);
        colors[ImGuiCol_WindowBg] = ImVec4(0.95f, 0.95f, 0.96f, 1.00f);
        colors[ImGuiCol_ChildBg] = ImVec4(0.91f, 0.91f, 0.93f, 1.00f);
        colors[ImGuiCol_PopupBg] = ImVec4(0.97f, 0.97f, 0.98f, 0.98f);
        colors[ImGuiCol_Border] = ImVec4(0.70f, 0.70f, 0.74f, 1.00f);
        colors[ImGuiCol_FrameBg] = ImVec4(0.86f, 0.86f, 0.89f, 1.00f);
        colors[ImGuiCol_FrameBgHovered] = ImVec4(0.80f, 0.80f, 0.84f, 1.00f);
        colors[ImGuiCol_FrameBgActive] = ImVec4(0.74f, 0.74f, 0.79f, 1.00f);
        colors[ImGuiCol_TitleBg] = ImVec4(0.90f, 0.90f, 0.92f, 1.00f);
        colors[ImGuiCol_TitleBgActive] = ImVec4(0.85f, 0.85f, 0.88f, 1.00f);
        colors[ImGuiCol_MenuBarBg] = ImVec4(0.90f, 0.90f, 0.92f, 1.00f);
        colors[ImGuiCol_ScrollbarBg] = ImVec4(0.90f, 0.90f, 0.92f, 1.00f);
        colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.64f, 0.64f, 0.69f, 1.00f);
        colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.55f, 0.55f, 0.60f, 1.00f);
        colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.45f, 0.45f, 0.50f, 1.00f);
        colors[ImGuiCol_CheckMark] = accent;
        colors[ImGuiCol_SliderGrab] = accent;
        colors[ImGuiCol_SliderGrabActive] = ImVec4(0.10f, 0.55f, 0.46f, 1.00f);
        colors[ImGuiCol_Button] = ImVec4(0.83f, 0.83f, 0.86f, 1.00f);
        colors[ImGuiCol_ButtonHovered] = ImVec4(0.76f, 0.76f, 0.80f, 1.00f);
        colors[ImGuiCol_ButtonActive] = ImVec4(0.69f, 0.69f, 0.74f, 1.00f);
        colors[ImGuiCol_Header] = ImVec4(0.62f, 0.88f, 0.82f, 1.00f);
        colors[ImGuiCol_HeaderHovered] = ImVec4(0.68f, 0.92f, 0.86f, 1.00f);
        colors[ImGuiCol_HeaderActive] = ImVec4(0.55f, 0.82f, 0.76f, 1.00f);
        colors[ImGuiCol_Separator] = ImVec4(0.72f, 0.72f, 0.76f, 1.00f);
        colors[ImGuiCol_TableHeaderBg] = ImVec4(0.87f, 0.87f, 0.90f, 1.00f);
        colors[ImGuiCol_TableRowBg] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
        colors[ImGuiCol_TableRowBgAlt] = ImVec4(0.00f, 0.00f, 0.00f, 0.03f);
        colors[ImGuiCol_TextSelectedBg] = ImVec4(0.30f, 0.80f, 0.68f, 0.30f);
        colors[ImGuiCol_Tab] = ImVec4(0.88f, 0.88f, 0.90f, 1.00f);
        colors[ImGuiCol_TabHovered] = ImVec4(0.75f, 0.90f, 0.86f, 1.00f);
        colors[ImGuiCol_TabSelected] = ImVec4(0.62f, 0.88f, 0.82f, 1.00f);
        colors[ImGuiCol_TabSelectedOverline] = accent;
        colors[ImGuiCol_TabDimmed] = ImVec4(0.92f, 0.92f, 0.94f, 1.00f);
        colors[ImGuiCol_TabDimmedSelected] = ImVec4(0.78f, 0.90f, 0.87f, 1.00f);
        colors[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0.10f, 0.55f, 0.46f, 0.60f);
    } else {
        colors[ImGuiCol_Text] = ImVec4(0.92f, 0.92f, 0.95f, 1.00f);
        colors[ImGuiCol_TextDisabled] = ImVec4(0.62f, 0.62f, 0.68f, 1.00f);
        colors[ImGuiCol_WindowBg] = ImVec4(0.08f, 0.08f, 0.09f, 1.00f);
        colors[ImGuiCol_ChildBg] = ImVec4(0.10f, 0.10f, 0.12f, 1.00f);
        colors[ImGuiCol_PopupBg] = ImVec4(0.10f, 0.10f, 0.12f, 0.98f);
        colors[ImGuiCol_Border] = ImVec4(0.20f, 0.20f, 0.24f, 1.00f);
        colors[ImGuiCol_FrameBg] = ImVec4(0.15f, 0.15f, 0.18f, 1.00f);
        colors[ImGuiCol_FrameBgHovered] = ImVec4(0.20f, 0.20f, 0.24f, 1.00f);
        colors[ImGuiCol_FrameBgActive] = ImVec4(0.24f, 0.24f, 0.28f, 1.00f);
        colors[ImGuiCol_TitleBg] = ImVec4(0.07f, 0.07f, 0.08f, 1.00f);
        colors[ImGuiCol_TitleBgActive] = ImVec4(0.09f, 0.09f, 0.10f, 1.00f);
        colors[ImGuiCol_MenuBarBg] = ImVec4(0.08f, 0.08f, 0.09f, 1.00f);
        colors[ImGuiCol_ScrollbarBg] = ImVec4(0.06f, 0.06f, 0.07f, 1.00f);
        colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.25f, 0.25f, 0.30f, 1.00f);
        colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.32f, 0.32f, 0.38f, 1.00f);
        colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.40f, 0.40f, 0.46f, 1.00f);
        colors[ImGuiCol_CheckMark] = accent;
        colors[ImGuiCol_SliderGrab] = accent;
        colors[ImGuiCol_SliderGrabActive] = ImVec4(0.40f, 0.90f, 0.78f, 1.00f);
        colors[ImGuiCol_Button] = ImVec4(0.16f, 0.16f, 0.20f, 1.00f);
        colors[ImGuiCol_ButtonHovered] = ImVec4(0.22f, 0.22f, 0.28f, 1.00f);
        colors[ImGuiCol_ButtonActive] = ImVec4(0.28f, 0.28f, 0.36f, 1.00f);
        colors[ImGuiCol_Header] = ImVec4(0.16f, 0.42f, 0.38f, 1.00f);
        colors[ImGuiCol_HeaderHovered] = ImVec4(0.20f, 0.52f, 0.46f, 1.00f);
        colors[ImGuiCol_HeaderActive] = ImVec4(0.24f, 0.60f, 0.53f, 1.00f);
        colors[ImGuiCol_Separator] = ImVec4(0.20f, 0.20f, 0.24f, 1.00f);
        colors[ImGuiCol_TableHeaderBg] = ImVec4(0.12f, 0.12f, 0.14f, 1.00f);
        colors[ImGuiCol_TableRowBg] = ImVec4(0.09f, 0.09f, 0.10f, 0.00f);
        colors[ImGuiCol_TableRowBgAlt] = ImVec4(1.00f, 1.00f, 1.00f, 0.03f);
        colors[ImGuiCol_TextSelectedBg] = ImVec4(0.30f, 0.80f, 0.68f, 0.35f);
        colors[ImGuiCol_Tab] = ImVec4(0.10f, 0.10f, 0.12f, 1.00f);
        colors[ImGuiCol_TabHovered] = ImVec4(0.18f, 0.46f, 0.41f, 1.00f);
        colors[ImGuiCol_TabSelected] = ImVec4(0.16f, 0.42f, 0.38f, 1.00f);
        colors[ImGuiCol_TabSelectedOverline] = accent;
        colors[ImGuiCol_TabDimmed] = ImVec4(0.09f, 0.09f, 0.10f, 1.00f);
        colors[ImGuiCol_TabDimmedSelected] = ImVec4(0.13f, 0.30f, 0.27f, 1.00f);
        colors[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0.20f, 0.55f, 0.47f, 0.60f);
    }
    colors[ImGuiCol_NavCursor] = accent;

    // Application UI scale (Phase 9F-E). Applied once over the freshly
    // assigned base metrics above; DPI scaling stays in the backends.
    if (uiScale != 1.0f) {
        style.ScaleAllSizes(uiScale);
    }
    ImGui::GetIO().FontGlobalScale = uiScale;
}

} // namespace answered::ui
