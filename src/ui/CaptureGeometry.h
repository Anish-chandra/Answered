#pragma once

// Pure capture-region geometry shared by the capture overlay, the preview
// flow and the automated tests. This header intentionally has no Windows or
// ImGui dependency so it can be tested headlessly.

#include <algorithm>
#include <cstdlib>

namespace answered {

struct CaptureRect
{
    int x{0};
    int y{0};
    int w{0};
    int h{0};

    bool operator==(const CaptureRect& other) const
    {
        return x == other.x && y == other.y && w == other.w && h == other.h;
    }
};

// Normalizes a drag from (startX, startY) to (endX, endY). The result always
// has a non-negative origin and non-negative dimensions, regardless of the
// drag direction.
inline CaptureRect normalizeCaptureSelection(int startX, int startY,
                                             int endX, int endY)
{
    CaptureRect rect;
    rect.x = std::min(startX, endX);
    rect.y = std::min(startY, endY);
    rect.w = std::abs(endX - startX);
    rect.h = std::abs(endY - startY);
    return rect;
}

// A selection is only usable when it covers at least one pixel in both
// directions.
inline bool isValidCaptureRegion(const CaptureRect& rect)
{
    return rect.w > 0 && rect.h > 0;
}

// Clips a rectangle to the [0, width) x [0, height) area.
inline CaptureRect clampCaptureRect(const CaptureRect& rect, int width, int height)
{
    if (width <= 0 || height <= 0) {
        return CaptureRect{};
    }
    const int left = std::max(0, rect.x);
    const int top = std::max(0, rect.y);
    const int right = std::min(width, rect.x + rect.w);
    const int bottom = std::min(height, rect.y + rect.h);
    CaptureRect clamped;
    clamped.x = left;
    clamped.y = top;
    clamped.w = std::max(0, right - left);
    clamped.h = std::max(0, bottom - top);
    return clamped;
}

// Converts a selection in window-client coordinates to screen coordinates.
inline CaptureRect clientToScreenRect(const CaptureRect& local, int originX, int originY)
{
    CaptureRect screen = local;
    screen.x += originX;
    screen.y += originY;
    return screen;
}

// Scales a source image to fit inside (maxWidth, maxHeight) while preserving
// aspect ratio. Never upscales beyond the source size.
inline void fitImageSize(int sourceWidth, int sourceHeight,
                         float maxWidth, float maxHeight,
                         float* outWidth, float* outHeight)
{
    float width = static_cast<float>(sourceWidth);
    float height = static_cast<float>(sourceHeight);
    if (sourceWidth <= 0 || sourceHeight <= 0) {
        width = 0.0f;
        height = 0.0f;
    } else if (maxWidth > 0.0f && maxHeight > 0.0f) {
        const float scale = std::min({ 1.0f, maxWidth / width, maxHeight / height });
        width *= scale;
        height *= scale;
    }
    if (outWidth != nullptr) {
        *outWidth = width;
    }
    if (outHeight != nullptr) {
        *outHeight = height;
    }
}

} // namespace answered
