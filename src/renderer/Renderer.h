#pragma once

#include <windows.h>
#include <d3d11.h>
#include <wrl.h>

#include "Logger.h"

namespace answered::renderer {

class Renderer
{
public:
    struct CreateParams {
        HWND hwnd{nullptr};
        int width{1280};
        int height{720};
        bool enableVsync{true};
    };

    Renderer(const CreateParams& params);
    virtual ~Renderer();

    bool initialize();
    bool resize(int width, int height);
    bool resizeAssistant(int width, int height);
    bool captureBackBuffer(const std::wstring& filePath);
    void shutdown();

    void beginFrame();
    void endFrame();

    ID3D11Device* getDevice() const { return m_device.Get(); }
    ID3D11DeviceContext* getDeviceContext() const { return m_deviceContext.Get(); }
    IDXGISwapChain* getSwapChain() const { return m_swapChain.Get(); }
    ID3D11RenderTargetView* getRenderTargetView() const { return m_renderTargetView.Get(); }

    // Assistant swap chain support. The assistant window shares this renderer's
    // D3D11 device/context but owns a second swap chain and render target view.
    void setUseAssistantRTV(bool enable) { m_useAssistantRTV = enable; }
    bool initializeAssistantSwapChain(HWND hwnd);

    IDXGISwapChain* getAssistantSwapChain() const { return m_assistantSwapChain.Get(); }
    ID3D11RenderTargetView* getAssistantRenderTargetView() const { return m_assistantRenderTargetView.Get(); }
    bool hasAssistantSwapChain() const { return m_assistantSwapChain != nullptr; }

private:
    void createSwapChain();
    void createRenderTarget();

    CreateParams m_params;

    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_deviceContext;
    Microsoft::WRL::ComPtr<IDXGISwapChain> m_swapChain;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_renderTargetBuffer;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_renderTargetView;

    // Assistant swap chain members
    bool m_useAssistantRTV{false};
    int m_assistantWidth{0};
    int m_assistantHeight{0};
    Microsoft::WRL::ComPtr<IDXGISwapChain> m_assistantSwapChain;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_assistantRenderTargetView;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_assistantRenderTargetBuffer;
};

} // namespace answered::renderer