#pragma once

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#include <wrl.h>
#include <string>

#include "Logger.h"

namespace answered {

class D3D11Renderer
{
public:
    struct CreateParams {
        HWND hwnd{nullptr};
        int width{1280};
        int height{720};
        bool enableVsync{true};
    };

    D3D11Renderer(const CreateParams& params);
    virtual ~D3D11Renderer();

    bool initialize();
    void shutdown();

    void beginFrame();
    void endFrame();

    // Accessors
    ID3D11Device* getDevice() const { return m_device.Get(); }
    ID3D11DeviceContext* getDeviceContext() const { return m_deviceContext.Get(); }
    IDXGISwapChain* getSwapChain() const { return m_swapChain.Get(); }
    ID3D11RenderTargetView* getRenderTargetView() const { return m_renderTargetView.Get(); }
    IDXGISwapChain* getAssistantSwapChain() const { return m_assistantSwapChain.Get(); }
    ID3D11RenderTargetView* getAssistantRenderTargetView() const { return m_assistantRenderTargetView.Get(); }
    D3D_FEATURE_LEVEL getFeatureLevel() const { return m_featureLevel; }

    void setUseAssistantRTV(bool enable) { m_useAssistantRTV = enable; }

private:
    void createDepthStencil();
    void initializeAssistantSwapChain(HWND hwnd);

    CreateParams m_params;

    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_deviceContext;
    Microsoft::WRL::ComPtr<IDXGISwapChain> m_swapChain;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_renderTargetBuffer;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_renderTargetView;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> m_depthStencilView;
    Microsoft::WRL::ComPtr<IDXGISwapChain> m_assistantSwapChain;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_assistantRenderTargetBuffer;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_assistantRenderTargetView;
    D3D_FEATURE_LEVEL m_featureLevel = D3D_FEATURE_LEVEL_11_0;
    bool m_vsyncEnabled{true};
    DXGI_SWAP_CHAIN_DESC m_bufferDesc{};
    bool m_useAssistantRTV{false};
};

} // namespace answered