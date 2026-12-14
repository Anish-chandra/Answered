#include "pch.h"
#include "core/ScreenCapture.h"

#include <windows.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <objidl.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <string>
#include <vector>

#include "core/BackgroundWindowResolver.h"
#include "core/PngEncoder.h"
#include "core/SafeWin32.h"
#include "core/Utf8.h"
#include "core/Win32Handles.h"

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace answered {

namespace {

using Microsoft::WRL::ComPtr;

// Balances COM initialization on whatever thread capture runs on.
class ComScope
{
public:
    ComScope()
    {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        m_shouldUninitialize = SUCCEEDED(hr);
        m_usable = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
    }
    ~ComScope()
    {
        if (m_shouldUninitialize) {
            ::CoUninitialize();
        }
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
    bool usable() const { return m_usable; }

private:
    bool m_shouldUninitialize{false};
    bool m_usable{false};
};

bool extractBgra(HDC memoryDc, HBITMAP bitmap, int width, int height,
                 std::vector<unsigned char>* pixels)
{
    if (memoryDc == nullptr || bitmap == nullptr || pixels == nullptr ||
        width <= 0 || height <= 0) {
        return false;
    }
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height; // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    std::vector<unsigned char> buffer(
        static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
    const int rows = ::GetDIBits(memoryDc, bitmap, 0, static_cast<UINT>(height),
                                buffer.data(), &info, DIB_RGB_COLORS);
    if (rows != height) {
        return false;
    }
    // Screen and window DCs report an undefined alpha channel.
    for (size_t i = 3; i < buffer.size(); i += 4) {
        buffer[i] = 255;
    }
    *pixels = std::move(buffer);
    return true;
}

// Crops a top-down BGRA image. Returns false when the crop is outside.
bool cropBgra(const std::vector<unsigned char>& source, int sourceWidth,
              int sourceHeight, int x, int y, int width, int height,
              std::vector<unsigned char>* out)
{
    if (out == nullptr || x < 0 || y < 0 || width <= 0 || height <= 0 ||
        x + width > sourceWidth || y + height > sourceHeight) {
        return false;
    }
    const size_t sourceStride = static_cast<size_t>(sourceWidth) * 4u;
    const size_t targetStride = static_cast<size_t>(width) * 4u;
    out->resize(targetStride * static_cast<size_t>(height));
    for (int row = 0; row < height; ++row) {
        std::memcpy(out->data() + static_cast<size_t>(row) * targetStride,
                    source.data() + static_cast<size_t>(y + row) * sourceStride +
                        static_cast<size_t>(x) * 4u,
                    targetStride);
    }
    return true;
}

bool writePngToMemory(const std::vector<unsigned char>& bgra, int width,
                      int height, std::vector<unsigned char>* pngOut)
{
    if (pngOut == nullptr || width <= 0 || height <= 0 ||
        bgra.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4u) {
        return false;
    }
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                  CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory)))) {
        return false;
    }

    ComPtr<IStream> memoryStream;
    if (FAILED(::CreateStreamOnHGlobal(nullptr, TRUE, &memoryStream))) {
        return false;
    }
    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromIStream(memoryStream.Get()))) {
        return false;
    }
    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) {
        return false;
    }
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> properties;
    if (FAILED(encoder->CreateNewFrame(&frame, &properties)) ||
        FAILED(frame->Initialize(properties.Get()))) {
        return false;
    }
    if (FAILED(frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height)))) {
        return false;
    }
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&format)) ||
        format != GUID_WICPixelFormat32bppBGRA) {
        return false;
    }
    const UINT stride = static_cast<UINT>(width) * 4u;
    const UINT size = stride * static_cast<UINT>(height);
    if (FAILED(frame->WritePixels(static_cast<UINT>(height), stride, size,
                                 const_cast<BYTE*>(bgra.data()))) ||
        FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
        return false;
    }

    HGLOBAL global = nullptr;
    if (FAILED(::GetHGlobalFromStream(memoryStream.Get(), &global)) ||
        global == nullptr) {
        return false;
    }
    const SIZE_T total = ::GlobalSize(global);
    const void* pointer = ::GlobalLock(global);
    if (pointer == nullptr || total == 0) {
        ::GlobalUnlock(global);
        return false;
    }
    pngOut->assign(static_cast<const unsigned char*>(pointer),
                   static_cast<const unsigned char*>(pointer) + total);
    ::GlobalUnlock(global);
    return !pngOut->empty();
}

// Captures the window rectangle (not just the DWM frame) into BGRA by asking
// the window to render itself. The DWM frame is cropped later.
//
// There is deliberately no screen-derived BitBlt fallback: reading a window DC
// can return the composited desktop, which includes whichever window is on top
// (previously Answered itself). A window that cannot render itself into a
// PrintWindow surface is reported as unsupported instead of returning a
// wrong-window image.
bool grabWindowPixels(HWND target, const RECT& windowRect,
                      std::vector<unsigned char>* pixels, std::string* error)
{
    const int width = windowRect.right - windowRect.left;
    const int height = windowRect.bottom - windowRect.top;
    if (width <= 0 || height <= 0) {
        *error = "The selected window has no visible area.";
        return false;
    }

    win32::UniqueHdc screenDc(::GetDC(nullptr), nullptr);
    if (!screenDc) {
        *error = "Could not access the desktop.";
        return false;
    }
    win32::UniqueHdc memoryDc(::CreateCompatibleDC(screenDc.get()));
    if (!memoryDc) {
        *error = "Could not allocate capture resources.";
        return false;
    }
    win32::UniqueGdiObject bitmap(
        ::CreateCompatibleBitmap(screenDc.get(), width, height));
    if (!bitmap) {
        *error = "Could not allocate capture resources.";
        return false;
    }

    {
        win32::SelectObjectGuard select(memoryDc.get(), bitmap.get());
        if (!select.succeeded()) {
            *error = "Could not prepare the capture surface.";
            return false;
        }
        // PrintWindow renders the target's own content, independent of
        // Z-order, so no other application can appear in the image. Its
        // return value is unreliable for some windows, so the pixels are
        // validated instead.
        ::PrintWindow(target, memoryDc.get(), PW_RENDERFULLCONTENT);
    }

    std::vector<unsigned char> captured;
    if (!extractBgra(memoryDc.get(), static_cast<HBITMAP>(bitmap.get()),
                     width, height, &captured)) {
        *error = "The selected window could not be read.";
        return false;
    }
    if (isBlankBgra(captured.data(), width, height)) {
        *error = "The selected window does not support background capture "
                 "(it rendered an empty image). It may be protected or "
                 "hardware-accelerated.";
        return false;
    }
    *pixels = std::move(captured);
    return true;
}

// Scales BGRA pixels down with GDI HALFTONE filtering.
bool downscaleBgra(const std::vector<unsigned char>& source, int sourceWidth,
                   int sourceHeight, int targetWidth, int targetHeight,
                   std::vector<unsigned char>* out)
{
    if (out == nullptr || sourceWidth <= 0 || sourceHeight <= 0 ||
        targetWidth <= 0 || targetHeight <= 0 ||
        targetWidth > sourceWidth || targetHeight > sourceHeight) {
        return false;
    }

    BITMAPINFO sourceInfo{};
    sourceInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    sourceInfo.bmiHeader.biWidth = sourceWidth;
    sourceInfo.bmiHeader.biHeight = sourceHeight; // bottom-up for DIB section
    sourceInfo.bmiHeader.biPlanes = 1;
    sourceInfo.bmiHeader.biBitCount = 32;
    sourceInfo.bmiHeader.biCompression = BI_RGB;

    void* dibBits = nullptr;
    win32::UniqueHdc sourceDc(::CreateCompatibleDC(nullptr));
    if (!sourceDc) {
        return false;
    }
    win32::UniqueGdiObject dib(::CreateDIBSection(sourceDc.get(), &sourceInfo,
                                                 DIB_RGB_COLORS, &dibBits,
                                                 nullptr, 0));
    if (!dib || dibBits == nullptr) {
        return false;
    }
    // The DIB is bottom-up; copy the top-down source row by row.
    const size_t stride = static_cast<size_t>(sourceWidth) * 4u;
    for (int row = 0; row < sourceHeight; ++row) {
        std::memcpy(static_cast<unsigned char*>(dibBits) +
                        static_cast<size_t>(sourceHeight - 1 - row) * stride,
                    source.data() + static_cast<size_t>(row) * stride, stride);
    }

    win32::UniqueHdc targetDc(::CreateCompatibleDC(sourceDc.get()));
    if (!targetDc) {
        return false;
    }
    win32::UniqueGdiObject targetBitmap(
        ::CreateCompatibleBitmap(sourceDc.get(), targetWidth, targetHeight));
    if (!targetBitmap) {
        return false;
    }

    bool ok = false;
    {
        win32::SelectObjectGuard sourceSelect(sourceDc.get(), dib.get());
        win32::SelectObjectGuard targetSelect(targetDc.get(), targetBitmap.get());
        if (sourceSelect.succeeded() && targetSelect.succeeded()) {
            ::SetStretchBltMode(targetDc.get(), HALFTONE);
            ::SetBrushOrgEx(targetDc.get(), 0, 0, nullptr);
            ok = ::StretchBlt(targetDc.get(), 0, 0, targetWidth, targetHeight,
                              sourceDc.get(), 0, 0, sourceWidth, sourceHeight,
                              SRCCOPY) != FALSE;
        }
    }
    // Extract only after the target bitmap is deselected.
    if (ok) {
        ok = extractBgra(targetDc.get(),
                         static_cast<HBITMAP>(targetBitmap.get()),
                         targetWidth, targetHeight, out);
    }
    return ok;
}

// Downscales to the configured bounds and encodes a PNG, enforcing limits.
bool finalizePixels(std::vector<unsigned char>& pixels, int& width, int& height,
                    const CaptureLimits& limits,
                    std::vector<unsigned char>* pngOut, std::string* error)
{
    int targetWidth = width;
    int targetHeight = height;
    fitCaptureSize(width, height, limits.maxWidth, limits.maxHeight,
                   &targetWidth, &targetHeight);
    if (targetWidth != width || targetHeight != height) {
        std::vector<unsigned char> scaled;
        if (!downscaleBgra(pixels, width, height, targetWidth, targetHeight,
                           &scaled)) {
            *error = "Could not resize the captured image.";
            return false;
        }
        pixels = std::move(scaled);
        width = targetWidth;
        height = targetHeight;
    }

    std::vector<unsigned char> png = encodePngInMemory(pixels, width, height);
    for (int attempt = 0; attempt < 4 && png.size() > limits.maxPngBytes &&
                           width > 320 && height > 240; ++attempt) {
        const int nextWidth = std::max(320, width * 3 / 4);
        const int nextHeight = std::max(240, height * 3 / 4);
        std::vector<unsigned char> scaled;
        if (!downscaleBgra(pixels, width, height, nextWidth, nextHeight,
                           &scaled)) {
            break;
        }
        pixels = std::move(scaled);
        width = nextWidth;
        height = nextHeight;
        png = encodePngInMemory(pixels, width, height);
    }
    if (png.empty()) {
        *error = "Could not encode the captured image.";
        return false;
    }
    if (png.size() > limits.maxPngBytes) {
        *error = "The captured image exceeds the attachment size limit.";
        return false;
    }
    *pngOut = std::move(png);
    return true;
}

} // namespace

bool isBlankBgra(const unsigned char* bgra, int width, int height)
{
    if (bgra == nullptr || width <= 0 || height <= 0) {
        return true;
    }
    // Sample a bounded grid: a uniform image (all black, all one color) is
    // blank; real window content varies.
    const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    const size_t step = std::max<size_t>(1, total / 4096);
    const unsigned char* first = bgra;
    for (size_t i = step; i < total; i += step) {
        const unsigned char* pixel = bgra + i * 4;
        if (pixel[0] != first[0] || pixel[1] != first[1] || pixel[2] != first[2]) {
            return false;
        }
    }
    return true;
}

void fitCaptureSize(int width, int height, int maxWidth, int maxHeight,
                    int* outWidth, int* outHeight)
{
    int resultWidth = width;
    int resultHeight = height;
    if (width <= 0 || height <= 0 || maxWidth <= 0 || maxHeight <= 0) {
        resultWidth = 0;
        resultHeight = 0;
    } else if (width > maxWidth || height > maxHeight) {
        const double scale = std::min(
            static_cast<double>(maxWidth) / width,
            static_cast<double>(maxHeight) / height);
        resultWidth = std::max(1, static_cast<int>(width * scale));
        resultHeight = std::max(1, static_cast<int>(height * scale));
    }
    if (outWidth != nullptr) {
        *outWidth = resultWidth;
    }
    if (outHeight != nullptr) {
        *outHeight = resultHeight;
    }
}

std::vector<unsigned char> encodePngInMemory(const std::vector<unsigned char>& bgra,
                                            int width, int height)
{
    std::vector<unsigned char> png;
    ComScope com;
    if (com.usable() && writePngToMemory(bgra, width, height, &png)) {
        return png;
    }
    // Fallback: the pure encoder always produces a valid (uncompressed) PNG.
    return encodePngFromBgra(width, height, bgra.data());
}

CaptureResult captureWindow(HWND target, const CaptureLimits& limits)
{
    CaptureResult result;
    result.timestampMs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());

    if (!win32::isValidWindow(target)) {
        result.error = "The selected window no longer exists.";
        return result;
    }
    if (::IsIconic(target)) {
        result.error = "The selected window is minimized.";
        return result;
    }

    RECT windowRect{};
    if (!win32::getWindowRect(target, &windowRect)) {
        result.error = "Could not read the selected window bounds.";
        return result;
    }
    const int windowWidth = windowRect.right - windowRect.left;
    const int windowHeight = windowRect.bottom - windowRect.top;
    if (windowWidth <= 0 || windowHeight <= 0) {
        result.error = "The selected window has no visible area.";
        return result;
    }
    if (static_cast<size_t>(windowWidth) * static_cast<size_t>(windowHeight) * 4u >
        limits.maxRawBytes) {
        result.error = "The selected window is too large to capture.";
        return result;
    }

    std::vector<unsigned char> pixels;
    std::string captureError;
    if (!grabWindowPixels(target, windowRect, &pixels, &captureError)) {
        result.error = captureError;
        return result;
    }

    // Crop to the DWM frame (excludes the invisible resize border) when the
    // frame lies inside the full window surface.
    RECT frame{};
    std::string frameError;
    if (resolveWindowBounds(target, &frame, &frameError)) {
        std::vector<unsigned char> cropped;
        if (cropBgra(pixels, windowWidth, windowHeight,
                     frame.left - windowRect.left, frame.top - windowRect.top,
                     frame.right - frame.left, frame.bottom - frame.top, &cropped)) {
            pixels = std::move(cropped);
            result.width = frame.right - frame.left;
            result.height = frame.bottom - frame.top;
        }
    }
    if (result.width <= 0 || result.height <= 0) {
        result.width = windowWidth;
        result.height = windowHeight;
    }

    // Downscale oversized captures, then re-encode smaller if the PNG still
    // exceeds the attachment limit.
    std::vector<unsigned char> png;
    std::string finalizeError;
    if (!finalizePixels(pixels, result.width, result.height, limits, &png,
                        &finalizeError)) {
        result.error = finalizeError;
        return result;
    }

    result.bgra = std::move(pixels);
    result.png = std::move(png);
    result.ok = true;
    if (win32::isValidWindow(target)) {
        result.sourceTitle = answered::to_utf8(win32::getWindowText(target));
        DWORD processId = 0;
        win32::getWindowThreadProcessId(target, &processId);
        result.sourceApplication = processNameForProcessId(processId);
    }
    return result;
}

CaptureResult captureScreenRect(const RECT& screenRect, const CaptureLimits& limits)
{
    CaptureResult result;
    result.timestampMs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());

    const int width = screenRect.right - screenRect.left;
    const int height = screenRect.bottom - screenRect.top;
    if (width <= 0 || height <= 0) {
        result.error = "The capture area is empty.";
        return result;
    }
    if (static_cast<size_t>(width) * static_cast<size_t>(height) * 4u >
        limits.maxRawBytes) {
        result.error = "The capture area is too large.";
        return result;
    }

    win32::UniqueHdc screenDc(::GetDC(nullptr), nullptr);
    if (!screenDc) {
        result.error = "Could not access the screen.";
        return result;
    }
    win32::UniqueHdc memoryDc(::CreateCompatibleDC(screenDc.get()));
    win32::UniqueGdiObject bitmap(
        ::CreateCompatibleBitmap(screenDc.get(), width, height));
    if (!memoryDc || !bitmap) {
        result.error = "Could not allocate capture resources.";
        return result;
    }

    bool copied = false;
    {
        win32::SelectObjectGuard select(memoryDc.get(), bitmap.get());
        copied = select.succeeded() &&
            ::BitBlt(memoryDc.get(), 0, 0, width, height, screenDc.get(),
                     screenRect.left, screenRect.top,
                     SRCCOPY | CAPTUREBLT) != FALSE;
    }
    std::vector<unsigned char> pixels;
    if (!copied || !extractBgra(memoryDc.get(),
                               static_cast<HBITMAP>(bitmap.get()),
                               width, height, &pixels)) {
        result.error = "Screen capture failed.";
        return result;
    }

    std::vector<unsigned char> png;
    std::string finalizeError;
    int finalWidth = width;
    int finalHeight = height;
    if (!finalizePixels(pixels, finalWidth, finalHeight, limits, &png,
                        &finalizeError)) {
        result.error = finalizeError;
        return result;
    }

    result.bgra = std::move(pixels);
    result.png = std::move(png);
    result.width = finalWidth;
    result.height = finalHeight;
    result.sourceApplication = "Desktop";
    result.sourceTitle = "Screen capture";
    result.ok = true;
    return result;
}

} // namespace answered
