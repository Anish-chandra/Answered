#include "pch.h"
#include "D3D11Renderer.h"

#include <d3d11.h>
#include <dxgi1_4.h>
#include <wrl.h>
#include <iostream>

#include "Logger.h"

using Microsoft::WRL::ComPtr;

namespace answered {

D3D11Renderer::D3D11Renderer(const CreateParams& params)
    : m_params(params)
    , m_vsyncEnabled(params.enableVsync)
{
}

D3D11Renderer::~D3D11Renderer()
{
    shutdown();
}

bool D3D11Renderer::initialize()
{
    HRESULT hr;

    // Setup swap chain description
    DXGI_SWAP_CHAIN_DESC swapChainDesc = {};
    swapChainDesc.BufferCount = 1;
    swapChainDesc.BufferDesc.Width = m_params.width;
    swapChainDesc.BufferDesc.Height = m_params.height;
    swapChainDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swapChainDesc.BufferDesc.RefreshRate.Numerator = 60;
    swapChainDesc.BufferDesc.RefreshRate.Denominator = 1;
    swapChainDesc.SampleDesc.Count = 1;
    swapChainDesc.SampleDesc.Quality = 0;
    swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    swapChainDesc.Flags = 0;

    // If hwnd is set, create swap chain with it
    if (m_params.hwnd != nullptr) {
        swapChainDesc.OutputWindow = m_params.hwnd;
        swapChainDesc.Windowed = TRUE;
    }

    // Create device and swap chain
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
    UINT createDeviceFlags = 0;
#if defined(_DEBUG)
    createDeviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    hr = D3D11CreateDeviceAndSwapChain(
        nullptr,                                          // pAdapter (null = default adapter)
        D3D_DRIVER_TYPE_HARDWARE,                        // DriverType
        nullptr,                                          // Software (null, not SOFTWARE)
        createDeviceFlags,                                // Flags
        &featureLevel,                                   // pFeatureLevels
        1,                                                // FeatureLevels
        D3D11_SDK_VERSION,                                // SDKVersion
        &swapChainDesc,                                   // pSwapChainDesc
        m_swapChain.GetAddressOf(),                     // ppSwapChain
        m_device.GetAddressOf(),                         // ppDevice
        &featureLevel,                                   // pFeatureLevel
        m_deviceContext.GetAddressOf());                // ppImmediateContext

    if (FAILED(hr)) {
        Logger::get().error("Failed to create D3D11 device and swap chain, hr=0x" + std::to_string(hr));
        return false;
    }

    Logger::get().info("D3D11 device created successfully, feature level: " + std::to_string(static_cast<int>(featureLevel)));

    // Retrieve back buffer from swap chain using GetBuffer
    hr = m_swapChain->GetBuffer(
        0, // back buffer index
        __uuidof(ID3D11Texture2D),
        reinterpret_cast<void**>(m_renderTargetBuffer.GetAddressOf())
    );
    if (SUCCEEDED(hr)) {
        hr = m_device->CreateRenderTargetView(m_renderTargetBuffer.Get(), nullptr, m_renderTargetView.GetAddressOf());
    }

    if (FAILED(hr)) {
        Logger::get().error("Failed to create render target view, hr=0x" + std::to_string(hr));
        return false;
    }

    // Set up viewport
    D3D11_VIEWPORT viewport{};
    viewport.Width = static_cast<float>(m_params.width);
    viewport.Height = static_cast<float>(m_params.height);
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;
    viewport.TopLeftX = 0.0f;
    viewport.TopLeftY = 0.0f;
    m_deviceContext->RSSetViewports(1, &viewport);

    // Create depth/stencil buffer (optional for ImGui, but good practice)
    createDepthStencil();

    Logger::get().info("D3D11Renderer initialized successfully");
    return true;
}

void D3D11Renderer::createDepthStencil()
{
    // Depth stencil description
    D3D11_TEXTURE2D_DESC depthStencilDesc{};
    depthStencilDesc.Width = m_params.width;
    depthStencilDesc.Height = m_params.height;
    depthStencilDesc.MipLevels = 1;
    depthStencilDesc.ArraySize = 1;
    depthStencilDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    depthStencilDesc.SampleDesc.Count = 1;
    depthStencilDesc.SampleDesc.Quality = 0;
    depthStencilDesc.Usage = D3D11_USAGE_DEFAULT;
    depthStencilDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    depthStencilDesc.CPUAccessFlags = 0;
    depthStencilDesc.MiscFlags = 0;

    ComPtr<ID3D11Texture2D> depthStencilTexture;
    HRESULT hr = m_device->CreateTexture2D(&depthStencilDesc, nullptr, depthStencilTexture.GetAddressOf());
    if (SUCCEEDED(hr)) {
        D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format = depthStencilDesc.Format;
        dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        hr = m_device->CreateDepthStencilView(depthStencilTexture.Get(), &dsvDesc, m_depthStencilView.GetAddressOf());
        if (FAILED(hr)) {
            Logger::get().error("Failed to create depth stencil view, hr=0x" + std::to_string(hr));
        }
    }
}

void D3D11Renderer::initializeAssistantSwapChain(HWND hwnd)
{
    // Create swap chain description sharing the same device and context,
    // but with a different output window (the assistant window).
    DXGI_SWAP_CHAIN_DESC swapChainDesc = m_bufferDesc;
    swapChainDesc.OutputWindow = hwnd;
    swapChainDesc.Windowed = TRUE;
    // Keep the same BufferCount, BufferDesc format, SampleDesc, BufferUsage, SwapEffect, Flags

    // Create the assistant swap chain using IDXGIFactory::CreateSwapChain.
    // This is the direct analog of ID3D11Device::CreateSwapChain().
    Microsoft::WRL::ComPtr<IDXGIFactory> factory;
    {
        Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;
        HRESULT hr = m_device.Get()->QueryInterface(IID_PPV_ARGS(&dxgiDevice));
        if (SUCCEEDED(hr)) {
            Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
            hr = dxgiDevice->GetParent(IID_PPV_ARGS(&adapter));
            if (SUCCEEDED(hr)) {
                hr = adapter->GetParent(IID_PPV_ARGS(&factory));
            }
        }
    }

    if (factory) {
        HRESULT hr = factory->CreateSwapChain(
            m_device.Get(),                                         // pAdapter (nullhal = default adapter, passed as device)
            &swapChainDesc,                                         // pSwapChainDesc
            m_assistantSwapChain.GetAddressOf()                     // ppSwapChain
        );
        if (FAILED(hr)) {
            Logger::get().error("Failed to create assistant swap chain via factory, hr=0x" + std::to_string(hr));
            return;
        }
    }
    else {
        Logger::get().error("Failed to obtain DXGI factory for assistant swap chain");
        return;
    }

    // Retrieve back buffer from assistant swap chain and create RTV
    HRESULT hr = m_assistantSwapChain->GetBuffer(
        0, // back buffer index
        __uuidof(ID3D11Texture2D),
        reinterpret_cast<void**>(m_assistantRenderTargetBuffer.GetAddressOf())
    );
    if (SUCCEEDED(hr)) {
        hr = m_device->CreateRenderTargetView(m_assistantRenderTargetBuffer.Get(), nullptr, m_assistantRenderTargetView.GetAddressOf());
    }
    if (FAILED(hr)) {
        Logger::get().error("Failed to create assistant render target view, hr=0x" + std::to_string(hr));
        m_assistantRenderTargetView.Reset();
        m_assistantSwapChain.Reset();
        return;
    }

    Logger::get().info("Assistant swap chain initialized successfully");
}

void D3D11Renderer::shutdown()
{
    // Release all COM objects (smart pointers handle this, but being explicit)
    m_depthStencilView.Reset();
    m_renderTargetView.Reset();
    m_renderTargetBuffer.Reset();
    m_assistantRenderTargetBuffer.Reset();
    m_assistantRenderTargetView.Reset();
    m_assistantSwapChain.Reset();
    m_deviceContext.Reset();
    m_device.Reset();
    m_swapChain.Reset();

    Logger::get().info("D3D11Renderer shutdown complete");
}

void D3D11Renderer::beginFrame()
{
    // Clear the appropriate render target view based on which swap chain is active
    if (m_useAssistantRTV && m_assistantRenderTargetView) {
        float clearColor[4] = { 0.1f, 0.1f, 0.1f, 1.0f }; // dark gray
        m_deviceContext->ClearRenderTargetView(m_assistantRenderTargetView.Get(), clearColor);
    }
    else {
        float clearColor[4] = { 0.1f, 0.1f, 0.1f, 1.0f }; // dark gray
        m_deviceContext->ClearRenderTargetView(m_renderTargetView.Get(), clearColor);
    }

    // Clear depth stencil (same for both)
    if (m_depthStencilView) {
        m_deviceContext->ClearDepthStencilView(m_depthStencilView.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
    }
}

void D3D11Renderer::endFrame()
{
    // Present the appropriate swap chain based on which RTV was active
    if (m_useAssistantRTV && m_assistantSwapChain) {
        m_assistantSwapChain->Present(m_vsyncEnabled ? 1 : 0, 0);
    }
    else if (m_swapChain) {
        m_swapChain->Present(m_vsyncEnabled ? 1 : 0, 0);
    }
}

} // namespace answered