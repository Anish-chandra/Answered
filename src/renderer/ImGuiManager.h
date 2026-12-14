#pragma once

#include <windows.h>
#include <d3d11.h>

#include <memory>

#include "Logger.h"

struct ImGuiContext;

namespace answered {

class ImGuiManager
{
public:
    ImGuiManager() = default;
    virtual ~ImGuiManager() = default;

    static ImGuiManager& get();

    // Initializes the primary (Dashboard) ImGui context and its Win32/DX11
    // backends. The context is left current.
    bool initialize(HWND hwnd, ID3D11Device* device, ID3D11DeviceContext* context);

    // Creates and initializes an additional ImGui context bound to its own
    // HWND. It shares the given D3D11 device/context but owns separate Win32
    // and DX11 backend data (fonts, draw data, input queue and UI state).
    // The previously current context is restored before returning.
    ImGuiContext* createContext(HWND hwnd, ID3D11Device* device, ID3D11DeviceContext* context);

    // Shuts down the backends and destroys a context created with
    // createContext(). Safe to call with nullptr.
    void destroyContext(ImGuiContext* ctx);

    // Shuts down the primary context and its backends. Idempotent.
    void shutdown();

    // These operate on the currently active context, so callers must select
    // the right context with ImGui::SetCurrentContext() first.
    void newFrame();
    void render();

    ImGuiContext* getContext() const { return m_context; }

private:
    static std::unique_ptr<ImGuiManager> s_instance;

    ImGuiContext* m_context{nullptr};
    bool m_initialized{false};
};

} // namespace answered
