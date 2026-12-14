#include "pch.h"
#include "windows/CaptureManager.h"

#include <windows.h>
#include <dxgi1_4.h>
#include <wrl.h>
#include <string>
#include <vector>
#include <iostream>

using Microsoft::WRL::ComPtr;

namespace answered {

void CaptureManager::update()
{
    m_captureSources.clear();

    // Try to get desktop duplication interface
    ComPtr<IDXGIFactory4> factory;
    HRESULT hr = CreateDXGIFactory2(DXGI_CREATE_FACTORY_DEBUG, IID_PPV_ARGS(&factory));

    if (SUCCEEDED(hr)) {
        ComPtr<IDXGIAdapter1> adapter;
        hr = factory->EnumAdapters1(0, &adapter);

        if (SUCCEEDED(hr)) {
            ComPtr<IDXGIOutput> output;
            hr = adapter->EnumOutputs(0, &output);

            if (SUCCEEDED(hr)) {
                // CORRECT APPROACH: Use IDXGIOutput::GetDesc() with DXGI_OUTPUT_DESC
                // This is the proper way to get the device name, as declared in the Windows SDK.
                DXGI_OUTPUT_DESC desc;
                hr = output->GetDesc(&desc);

                if (SUCCEEDED(hr)) {
                    CaptureSource source{};
                    // Use DXGI_OUTPUT_DESC::DeviceName - the correct field for the display device name
                    source.m_desktopName = desc.DeviceName;
                    // Convert to lowercase for searching
                    std::wstring nameLower = source.m_desktopName;
                    for (auto& c : nameLower) c = static_cast<wchar_t>(::towlower(c));
                    m_captureSources.push_back(source);
                }
            }
        }
    }

    Logger::get().debug("Capture source enumeration complete, found " + std::to_string(m_captureSources.size()) + " sources");
}

std::vector<CaptureSource> CaptureManager::getSources() const
{
    return m_captureSources;
}

std::vector<CaptureSource> CaptureManager::searchSources(const std::wstring& searchTerm) const
{
    std::vector<CaptureSource> results;
    if (searchTerm.empty()) {
        return getSources();
    }

    for (const auto& src : m_captureSources) {
        std::wstring nameLower = src.m_desktopName;
        std::wstring termLower = searchTerm;
        for (auto& c : nameLower) c = static_cast<wchar_t>(::towlower(c));
        for (auto& c : termLower) c = static_cast<wchar_t>(::towlower(c));

        if (nameLower.find(termLower) != std::wstring::npos) {
            results.push_back(src);
        }
    }

    return results;
}

bool CaptureManager::refresh()
{
    m_captureSources.clear();
    update();
    return !m_captureSources.empty();
}

// Constructor and destructor are defined in the header with = default
// Definition removed from cpp to avoid C2084 duplicate

} // namespace answered