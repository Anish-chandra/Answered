#include "pch.h"
#include "ui/CaptureOverlay.h"

#include <imgui.h>
#include <windows.h>
#include <dwmapi.h>

#include <algorithm>
#include <string>
#include <vector>

#include "core/ScreenCapture.h"
#include "core/SafeWin32.h"
#include "ui/CaptureGeometry.h"

#pragma comment(lib, "dwmapi.lib")

namespace answered {

void CaptureOverlay::startCapture(HWND owner)
{
    reset();
    m_owner = owner;
    m_active = win32::isValidWindow(owner);
    if (!m_active) {
        m_error = "The Assistant window is not available.";
        m_cancelled = true;
    }
}

void CaptureOverlay::reset()
{
    m_active = false;
    m_hasImage = false;
    m_cancelled = false;
    m_error.clear();
    m_imagePixels.clear();
    m_imagePng.clear();
    m_imageWidth = 0;
    m_imageHeight = 0;
    m_dragging = false;
    m_startX = 0;
    m_startY = 0;
}

bool CaptureOverlay::render()
{
    if (!m_active) {
        return true;
    }
    if (!win32::isValidWindow(m_owner)) {
        m_error = "The Assistant window was closed during capture.";
        m_cancelled = true;
        m_active = false;
        return true;
    }

    ImGuiIO& io = ImGui::GetIO();

    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.45f));
    const bool open = ImGui::Begin(
        "##CaptureOverlay", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (!open) {
        ImGui::End();
        return false;
    }

    ImGui::SetCursorPos(ImVec2(16.0f, 16.0f));
    ImGui::TextColored(ImVec4(1.0f, 1.0f, 1.0f, 1.0f),
                       "Drag to select an area. Esc cancels.");

    const ImVec2 mouse = io.MousePos;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        m_dragging = true;
        m_startX = static_cast<int>(mouse.x);
        m_startY = static_cast<int>(mouse.y);
    }

    if (m_dragging) {
        const CaptureRect local = normalizeCaptureSelection(
            m_startX, m_startY, static_cast<int>(mouse.x), static_cast<int>(mouse.y));
        ImGui::GetWindowDrawList()->AddRect(
            ImVec2(static_cast<float>(local.x), static_cast<float>(local.y)),
            ImVec2(static_cast<float>(local.x + local.w),
                   static_cast<float>(local.y + local.h)),
            IM_COL32(255, 255, 255, 230), 0.0f, 0, 2.0f);

        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            m_dragging = false;
            if (!isValidCaptureRegion(local)) {
                // Keep the overlay running; a zero-area drag captures nothing.
            } else {
                POINT origin{ 0, 0 };
                if (!win32::clientToScreen(m_owner, &origin)) {
                    m_error = "The Assistant window is no longer available.";
                    m_cancelled = true;
                    m_active = false;
                } else {
                    CaptureRect screenRect =
                        clientToScreenRect(local, origin.x, origin.y);

                    // Clamp to the virtual desktop (multi-monitor safe).
                    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
                    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
                    const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
                    const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
                    CaptureRect relative{ screenRect.x - vx, screenRect.y - vy,
                                          screenRect.w, screenRect.h };
                    relative = clampCaptureRect(relative, vw, vh);
                    relative.x += vx;
                    relative.y += vy;

                    if (!isValidCaptureRegion(relative)) {
                        m_error = "The selected area is outside the screen.";
                        m_cancelled = true;
                        m_active = false;
                    } else {
                        RECT rect{ relative.x, relative.y,
                                   relative.x + relative.w,
                                   relative.y + relative.h };
                        // Hide the Assistant (and its dim overlay) while the
                        // pixels are read, otherwise the screenshot would
                        // contain the overlay itself. Transparent and
                        // user-initiated: nothing is excluded from capture.
                        const bool wasVisible =
                            win32::isValidWindow(m_owner) && ::IsWindowVisible(m_owner);
                        if (wasVisible) {
                            ::ShowWindow(m_owner, SW_HIDE);
                            ::DwmFlush();
                        }
                        const CaptureResult result = captureScreenRect(rect);
                        if (wasVisible && win32::isValidWindow(m_owner)) {
                            ::ShowWindow(m_owner, SW_SHOW);
                            ::DwmFlush();
                        }
                        if (!result.ok) {
                            m_error = result.error.empty()
                                ? "Screen capture failed."
                                : result.error;
                            m_cancelled = true;
                        } else {
                            m_imagePixels = result.bgra;
                            m_imagePng = result.png;
                            m_imageWidth = result.width;
                            m_imageHeight = result.height;
                            m_hasImage = true;
                            m_cancelled = false;
                        }
                        m_active = false;
                    }
                }
            }
        }
    }

    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        m_hasImage = false;
        m_cancelled = true;
        m_active = false;
    }

    ImGui::End();
    return !m_active;
}

// Process-wide overlay instance.
CaptureOverlay g_captureOverlay;

} // namespace answered
