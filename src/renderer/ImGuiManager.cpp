#include "pch.h"
#include "renderer/ImGuiManager.h"

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>

namespace answered {

// Static instance initialization
std::unique_ptr<ImGuiManager> ImGuiManager::s_instance;

namespace {

// Loads the application font (Segoe UI) at a DPI-scaled size. Falls back to
// the built-in font when the system font cannot be loaded.
void configureFonts(HWND hwnd)
{
    ImGuiIO& io = ImGui::GetIO();
    UINT dpi = 96;
    if (hwnd != nullptr) {
        dpi = ::GetDpiForWindow(hwnd);
        if (dpi == 0) {
            dpi = 96;
        }
    }
    const float fontSize = 15.0f * static_cast<float>(dpi) / 96.0f;
    ImFontConfig config;
    config.OversampleH = 2;
    config.OversampleV = 2;
    config.PixelSnapH = true;
    if (io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf",
                                    fontSize, &config) == nullptr) {
        io.Fonts->AddFontDefault();
    }
}

} // namespace

ImGuiManager& ImGuiManager::get()
{
    if (!s_instance) {
        s_instance = std::make_unique<ImGuiManager>();
    }
    return *s_instance;
}

bool ImGuiManager::initialize(HWND hwnd, ID3D11Device* device, ID3D11DeviceContext* context)
{
    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    m_context = ImGui::CreateContext();
    if (m_context == nullptr) {
        return false;
    }
    ImGui::SetCurrentContext(m_context);

    configureFonts(hwnd);

    if (!ImGui_ImplWin32_Init(hwnd)) {
        ImGui::DestroyContext(m_context);
        m_context = nullptr;
        return false;
    }
    if (!ImGui_ImplDX11_Init(device, context)) {
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(m_context);
        m_context = nullptr;
        return false;
    }

    // Setup style
    ImGui::StyleColorsDark(); // Use dark theme

    // Phase 9F-E: keyboard navigation (Tab / Shift+Tab, arrow keys, Enter to
    // activate). Focus is drawn with ImGuiCol_NavCursor from the theme.
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    m_initialized = true;
    Logger::get().info("ImGuiManager initialized successfully");
    return true;
}

ImGuiContext* ImGuiManager::createContext(HWND hwnd, ID3D11Device* device, ID3D11DeviceContext* context)
{
    ImGuiContext* previous = ImGui::GetCurrentContext();

    ImGuiContext* created = ImGui::CreateContext();
    if (created == nullptr) {
        return nullptr;
    }

    ImGui::SetCurrentContext(created);
    configureFonts(hwnd);
    if (!ImGui_ImplWin32_Init(hwnd)) {
        ImGui::DestroyContext(created);
        ImGui::SetCurrentContext(previous);
        return nullptr;
    }
    if (!ImGui_ImplDX11_Init(device, context)) {
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(created);
        ImGui::SetCurrentContext(previous);
        return nullptr;
    }
    ImGui::StyleColorsDark();

    // Phase 9F-E: keyboard navigation for the second (Assistant) context too.
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    // The caller explicitly selects contexts before rendering; restore the
    // previous one so initialization has no surprising side effects.
    ImGui::SetCurrentContext(previous);
    return created;
}

void ImGuiManager::destroyContext(ImGuiContext* ctx)
{
    if (ctx == nullptr) {
        return;
    }

    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(ctx);
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext(ctx);
    if (previous != ctx) {
        ImGui::SetCurrentContext(previous);
    }
}

void ImGuiManager::shutdown()
{
    if (!m_initialized && m_context == nullptr) {
        return;
    }

    ImGuiContext* contextToDestroy = m_context;
    if (contextToDestroy != nullptr) {
        ImGui::SetCurrentContext(contextToDestroy);
    }
    if (m_initialized) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
    }
    if (contextToDestroy != nullptr) {
        ImGui::DestroyContext(contextToDestroy);
        m_context = nullptr;
    }
    // Never restore a context that was just destroyed: that left GImGui
    // pointing at freed memory (use-after-free on the next ImGui call).
    ImGui::SetCurrentContext(nullptr);
    m_initialized = false;

    // Clean up static instance if needed
    if (s_instance) {
        s_instance.reset();
    }
}

void ImGuiManager::newFrame()
{
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
}

void ImGuiManager::render()
{
    ImGui::Render();
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

} // namespace answered
