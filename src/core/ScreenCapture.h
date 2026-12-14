#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace answered {

// One successful (or failed) capture. The raw BGRA buffer feeds the preview
// texture; the PNG buffer is what the attachment pipeline stores. No file
// path exists because nothing is written to disk.
struct CaptureResult
{
    bool ok{false};
    std::string error;
    std::vector<unsigned char> bgra; // top-down BGRA
    std::vector<unsigned char> png;  // encoded PNG bytes
    int width{0};
    int height{0};
    std::string sourceApplication;
    std::string sourceTitle;
    uint64_t timestampMs{0};
};

struct CaptureLimits
{
    int maxWidth{3840};
    int maxHeight{2160};
    size_t maxPngBytes{5ull * 1024ull * 1024ull};
    size_t maxRawBytes{64ull * 1024ull * 1024ull};
};

// Pure: returns true when every sampled pixel is identical (a blank capture,
// typically a protected or hardware-accelerated window).
bool isBlankBgra(const unsigned char* bgra, int width, int height);

// Pure: largest size that fits in (maxWidth, maxHeight), preserving aspect
// ratio, never upscaling.
void fitCaptureSize(int width, int height, int maxWidth, int maxHeight,
                    int* outWidth, int* outHeight);

// Captures one window into memory (BGRA + PNG). Never writes a file.
// Validates the HWND, rejects minimized windows, detects blank captures,
// downscales oversized images and enforces memory/attachment limits.
CaptureResult captureWindow(HWND target, const CaptureLimits& limits = {});

// Captures a rectangle of the desktop (virtual-screen coordinates) into
// memory. Used for full-screen capture and by the region overlay.
CaptureResult captureScreenRect(const RECT& screenRect, const CaptureLimits& limits = {});

// Encodes a top-down BGRA buffer as PNG bytes using WIC (empty on failure).
std::vector<unsigned char> encodePngInMemory(const std::vector<unsigned char>& bgra,
                                            int width, int height);

} // namespace answered
