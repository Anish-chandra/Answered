#include "pch.h"
#include "renderer/Renderer.h"

#include <d3d11.h>
#include <dxgi1_4.h>
#include <iostream>
#include <fstream>
#include <vector>

#include "Logger.h"

using Microsoft::WRL::ComPtr;

namespace answered::renderer {

Renderer::Renderer(const CreateParams& params)
    : m_params(params)
{
}

Renderer::~Renderer()
{
    shutdown();
}

bool Renderer::initialize()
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
    swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapChainDesc.OutputWindow = m_params.hwnd;
    swapChainDesc.SampleDesc.Count = 1;
    swapChainDesc.SampleDesc.Quality = 0;
    swapChainDesc.Windowed = TRUE;

    // Create device and swap chain
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
    UINT createDeviceFlags = 0;
#if defined(DEBUG) || defined(_DEBUG)
    createDeviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    auto createDevice = [&](D3D_DRIVER_TYPE driverType) -> HRESULT {
        return D3D11CreateDeviceAndSwapChain(
            nullptr,                                          // pAdapter (null = default adapter)
            driverType,                                       // DriverType
            nullptr,                                          // Software (null, not SOFTWARE)
            createDeviceFlags,                                // Flags
            nullptr,                                          // pFeatureLevels (null = default list)
            0,                                                // FeatureLevels
            D3D11_SDK_VERSION,                                // SDKVersion
            &swapChainDesc,                                   // pSwapChainDesc
            m_swapChain.GetAddressOf(),                       // ppSwapChain
            m_device.GetAddressOf(),                          // ppDevice
            &featureLevel,                                    // pFeatureLevel
            m_deviceContext.GetAddressOf());                  // ppImmediateContext
    };

    hr = createDevice(D3D_DRIVER_TYPE_HARDWARE);
    if (FAILED(hr)) {
        Logger::get().warn("Hardware D3D11 device creation failed, trying WARP, hr=0x" + std::to_string(hr));
        m_swapChain.Reset();
        m_device.Reset();
        m_deviceContext.Reset();
        hr = createDevice(D3D_DRIVER_TYPE_WARP);
    }

    if (FAILED(hr)) {
        Logger::get().error("Failed to create D3D11 device and swap chain, hr=0x" + std::to_string(hr));
        return false;
    }

    Logger::get().info("D3D11 device created successfully, feature level: " + std::to_string(static_cast<int>(featureLevel)));

    // Create render target view from swap chain buffer
    hr = m_swapChain->GetBuffer(
        0, // back buffer index
        __uuidof(ID3D11Texture2D),
        reinterpret_cast<void**>(m_renderTargetBuffer.GetAddressOf())
    );
    if (FAILED(hr)) {
        Logger::get().error("Failed to get swap chain buffer");
        return false;
    }

    hr = m_device->CreateRenderTargetView(m_renderTargetBuffer.Get(), nullptr, m_renderTargetView.GetAddressOf());
    if (FAILED(hr)) {
        Logger::get().error("Failed to create render target view");
        return false;
    }

    // Set render target
    ID3D11RenderTargetView* const pRenderTargetView = m_renderTargetView.Get();
    m_deviceContext->OMSetRenderTargets(1, &pRenderTargetView, nullptr);

    // Set viewport
    D3D11_VIEWPORT viewport{};
    viewport.Width = static_cast<float>(m_params.width);
    viewport.Height = static_cast<float>(m_params.height);
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;
    viewport.TopLeftX = 0.0f;
    viewport.TopLeftY = 0.0f;
    m_deviceContext->RSSetViewports(1, &viewport);

    Logger::get().info("Renderer initialized successfully");
    return true;
}

bool Renderer::captureBackBuffer(const std::wstring& filePath)
{
    if (!m_swapChain || !m_device || !m_deviceContext) {
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuffer;
    HRESULT hr = m_swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D),
        reinterpret_cast<void**>(backBuffer.GetAddressOf()));
    if (FAILED(hr)) {
        Logger::get().error("Failed to get back buffer for capture, hr=0x" + std::to_string(hr));
        return false;
    }

    D3D11_TEXTURE2D_DESC desc{};
    backBuffer->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    hr = m_device->CreateTexture2D(&desc, nullptr, staging.GetAddressOf());
    if (FAILED(hr)) {
        Logger::get().error("Failed to create staging texture for capture, hr=0x" + std::to_string(hr));
        return false;
    }

    m_deviceContext->CopyResource(staging.Get(), backBuffer.Get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = m_deviceContext->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        Logger::get().error("Failed to map staging texture for capture, hr=0x" + std::to_string(hr));
        return false;
    }

    const int width = static_cast<int>(desc.Width);
    const int height = static_cast<int>(desc.Height);
    const int rowSize = ((width * 3) + 3) & ~3;
    const int imageSize = rowSize * height;
    const int fileSize = 14 + 40 + imageSize;

    std::string narrowPath = answered::to_utf8(filePath);
    std::ofstream file(narrowPath, std::ios::binary);
    if (!file.is_open()) {
        m_deviceContext->Unmap(staging.Get(), 0);
        Logger::get().error("Failed to open capture file: " + narrowPath);
        return false;
    }

    auto write32 = [](unsigned char* p, unsigned int value) {
        p[0] = static_cast<unsigned char>(value & 0xFF);
        p[1] = static_cast<unsigned char>((value >> 8) & 0xFF);
        p[2] = static_cast<unsigned char>((value >> 16) & 0xFF);
        p[3] = static_cast<unsigned char>((value >> 24) & 0xFF);
    };

    unsigned char fileHeader[14]{ 'B', 'M' };
    write32(fileHeader + 2, static_cast<unsigned int>(fileSize));
    write32(fileHeader + 10, 54);

    unsigned char infoHeader[40]{};
    write32(infoHeader, 40);
    write32(infoHeader + 4, static_cast<unsigned int>(width));
    write32(infoHeader + 8, static_cast<unsigned int>(height));
    infoHeader[12] = 1;  // planes
    infoHeader[14] = 24; // bits per pixel
    write32(infoHeader + 20, static_cast<unsigned int>(imageSize));
    write32(infoHeader + 24, 2835); // 72 DPI
    write32(infoHeader + 28, 2835);

    file.write(reinterpret_cast<const char*>(fileHeader), 14);
    file.write(reinterpret_cast<const char*>(infoHeader), 40);

    std::vector<unsigned char> row(static_cast<size_t>(rowSize), 0);
    const unsigned char* pixels = static_cast<const unsigned char*>(mapped.pData);
    for (int y = height - 1; y >= 0; --y) {
        const unsigned char* src = pixels + static_cast<size_t>(y) * mapped.RowPitch;
        for (int x = 0; x < width; ++x) {
            row[static_cast<size_t>(x) * 3 + 0] = src[x * 4 + 0]; // B
            row[static_cast<size_t>(x) * 3 + 1] = src[x * 4 + 1]; // G
            row[static_cast<size_t>(x) * 3 + 2] = src[x * 4 + 2]; // R
        }
        file.write(reinterpret_cast<const char*>(row.data()), rowSize);
    }
    file.close();

    m_deviceContext->Unmap(staging.Get(), 0);
    Logger::get().info("Captured back buffer to " + narrowPath);
    return true;
}

bool Renderer::resize(int width, int height)
{
    if (!m_swapChain || !m_device || !m_deviceContext) {
        return false;
    }
    if (width <= 0 || height <= 0) {
        return false;
    }
    if (width == m_params.width && height == m_params.height) {
        return true;
    }

    m_deviceContext->OMSetRenderTargets(0, nullptr, nullptr);
    m_renderTargetView.Reset();
    m_renderTargetBuffer.Reset();

    HRESULT hr = m_swapChain->ResizeBuffers(
        0,
        static_cast<UINT>(width),
        static_cast<UINT>(height),
        DXGI_FORMAT_UNKNOWN,
        0);
    if (FAILED(hr)) {
        Logger::get().error("Failed to resize swap chain, hr=0x" + std::to_string(hr));
        return false;
    }

    m_params.width = width;
    m_params.height = height;

    hr = m_swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D),
        reinterpret_cast<void**>(m_renderTargetBuffer.GetAddressOf()));
    if (FAILED(hr)) {
        Logger::get().error("Failed to get resized swap chain buffer, hr=0x" + std::to_string(hr));
        return false;
    }

    hr = m_device->CreateRenderTargetView(m_renderTargetBuffer.Get(), nullptr,
        m_renderTargetView.GetAddressOf());
    if (FAILED(hr)) {
        Logger::get().error("Failed to recreate render target view, hr=0x" + std::to_string(hr));
        return false;
    }

    D3D11_VIEWPORT viewport{};
    viewport.Width = static_cast<float>(width);
    viewport.Height = static_cast<float>(height);
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;
    m_deviceContext->RSSetViewports(1, &viewport);

    return true;
}

bool Renderer::initializeAssistantSwapChain(HWND hwnd)
{
    if (!m_device || !m_deviceContext) {
        Logger::get().error("Cannot create assistant swap chain: renderer device not initialized");
        return false;
    }
    if (!hwnd) {
        Logger::get().error("Cannot create assistant swap chain: invalid HWND");
        return false;
    }
    if (m_assistantSwapChain) {
        return true;
    }

    RECT clientRect{};
    GetClientRect(hwnd, &clientRect);
    const int width = (clientRect.right - clientRect.left) > 0 ? (clientRect.right - clientRect.left) : 400;
    const int height = (clientRect.bottom - clientRect.top) > 0 ? (clientRect.bottom - clientRect.top) : 300;

    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferCount = 1;
    desc.BufferDesc.Width = static_cast<UINT>(width);
    desc.BufferDesc.Height = static_cast<UINT>(height);
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BufferDesc.RefreshRate.Numerator = 60;
    desc.BufferDesc.RefreshRate.Denominator = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.OutputWindow = hwnd;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    // Obtain the DXGI factory from the existing device so the second swap
    // chain is created on the same adapter/device.
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;
    HRESULT hr = m_device.As(&dxgiDevice);
    if (FAILED(hr)) {
        Logger::get().error("Failed to query IDXGIDevice for assistant swap chain");
        return false;
    }

    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    hr = dxgiDevice->GetParent(IID_PPV_ARGS(&adapter));
    if (FAILED(hr)) {
        Logger::get().error("Failed to query IDXGIAdapter for assistant swap chain");
        return false;
    }

    Microsoft::WRL::ComPtr<IDXGIFactory> factory;
    hr = adapter->GetParent(IID_PPV_ARGS(&factory));
    if (FAILED(hr)) {
        Logger::get().error("Failed to query IDXGIFactory for assistant swap chain");
        return false;
    }

    hr = factory->CreateSwapChain(m_device.Get(), &desc, m_assistantSwapChain.GetAddressOf());
    if (FAILED(hr)) {
        Logger::get().error("Failed to create assistant swap chain, hr=0x" + std::to_string(hr));
        m_assistantSwapChain.Reset();
        return false;
    }

    hr = m_assistantSwapChain->GetBuffer(
        0,
        __uuidof(ID3D11Texture2D),
        reinterpret_cast<void**>(m_assistantRenderTargetBuffer.GetAddressOf()));
    if (FAILED(hr)) {
        Logger::get().error("Failed to get assistant swap chain buffer, hr=0x" + std::to_string(hr));
        m_assistantSwapChain.Reset();
        return false;
    }

    hr = m_device->CreateRenderTargetView(
        m_assistantRenderTargetBuffer.Get(), nullptr, m_assistantRenderTargetView.GetAddressOf());
    if (FAILED(hr)) {
        Logger::get().error("Failed to create assistant render target view, hr=0x" + std::to_string(hr));
        m_assistantRenderTargetBuffer.Reset();
        m_assistantSwapChain.Reset();
        return false;
    }

    m_assistantWidth = width;
    m_assistantHeight = height;
    Logger::get().info("Assistant swap chain initialized successfully");
    return true;
}

bool Renderer::resizeAssistant(int width, int height)
{
    if (!m_assistantSwapChain || !m_device || !m_deviceContext) {
        return false;
    }
    if (width <= 0 || height <= 0) {
        return false;
    }
    if (width == m_assistantWidth && height == m_assistantHeight) {
        return true;
    }

    // Unbind the assistant RTV before releasing it.
    m_deviceContext->OMSetRenderTargets(0, nullptr, nullptr);
    m_assistantRenderTargetView.Reset();
    m_assistantRenderTargetBuffer.Reset();

    HRESULT hr = m_assistantSwapChain->ResizeBuffers(
        0,
        static_cast<UINT>(width),
        static_cast<UINT>(height),
        DXGI_FORMAT_UNKNOWN,
        0);
    if (FAILED(hr)) {
        Logger::get().error("Failed to resize assistant swap chain, hr=0x" + std::to_string(hr));
        return false;
    }

    hr = m_assistantSwapChain->GetBuffer(
        0,
        __uuidof(ID3D11Texture2D),
        reinterpret_cast<void**>(m_assistantRenderTargetBuffer.GetAddressOf()));
    if (FAILED(hr)) {
        Logger::get().error("Failed to get resized assistant buffer, hr=0x" + std::to_string(hr));
        return false;
    }

    hr = m_device->CreateRenderTargetView(
        m_assistantRenderTargetBuffer.Get(), nullptr, m_assistantRenderTargetView.GetAddressOf());
    if (FAILED(hr)) {
        Logger::get().error("Failed to recreate assistant render target view, hr=0x" + std::to_string(hr));
        return false;
    }

    m_assistantWidth = width;
    m_assistantHeight = height;
    return true;
}

void Renderer::shutdown(){
    m_assistantRenderTargetBuffer.Reset();
    m_assistantRenderTargetView.Reset();
    m_assistantSwapChain.Reset();
    m_renderTargetView.Reset();
    m_renderTargetBuffer.Reset();
    m_deviceContext.Reset();
    m_device.Reset();
    m_swapChain.Reset();

    Logger::get().info("Renderer shutdown complete");
}

void Renderer::beginFrame()
{
    if (!m_deviceContext) {
        return;
    }

    ID3D11RenderTargetView* renderTarget = m_useAssistantRTV
        ? m_assistantRenderTargetView.Get()
        : m_renderTargetView.Get();
    if (!renderTarget) {
        return;
    }

    // Bind the target for this window and size the viewport to match its
    // back buffer, so the Dashboard and Assistant can be drawn back-to-back
    // on the same immediate context without inheriting each other's state.
    m_deviceContext->OMSetRenderTargets(1, &renderTarget, nullptr);

    D3D11_VIEWPORT viewport{};
    if (m_useAssistantRTV) {
        viewport.Width = static_cast<float>(m_assistantWidth);
        viewport.Height = static_cast<float>(m_assistantHeight);
    } else {
        viewport.Width = static_cast<float>(m_params.width);
        viewport.Height = static_cast<float>(m_params.height);
    }
    viewport.MinDepth = 0.0f;
    viewport.MaxDepth = 1.0f;
    viewport.TopLeftX = 0.0f;
    viewport.TopLeftY = 0.0f;
    m_deviceContext->RSSetViewports(1, &viewport);

    // Clear with dark color
    float clearColor[4] = { 0.1f, 0.1f, 0.1f, 1.0f };
    m_deviceContext->ClearRenderTargetView(renderTarget, clearColor);
}

void Renderer::endFrame()
{
    IDXGISwapChain* swapChain = m_useAssistantRTV ? m_assistantSwapChain.Get() : m_swapChain.Get();
    if (swapChain) {
        // The Assistant chain is presented without vsync so the two presents in
        // one iteration do not stack into a single 30 Hz refresh.
        const UINT syncInterval = (m_useAssistantRTV || !m_params.enableVsync) ? 0u : 1u;
        swapChain->Present(syncInterval, 0);
    }
}

} // namespace answered::renderer