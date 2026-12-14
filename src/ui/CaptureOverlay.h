#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace answered {

// Region-selection overlay for the floating Assistant.
//
// The overlay covers the Assistant window; the user drags a rectangle and the
// selected screen region is captured into memory: BGRA pixels for the preview
// texture and PNG bytes for the attachment. Esc cancels. No file is written.
class CaptureOverlay
{
public:
    CaptureOverlay() = default;
    ~CaptureOverlay() = default;

    // Starts a new region-selection session owned by `owner`.
    void startCapture(HWND owner);

    // Renders the selection overlay. Returns true when the session ended
    // (an image was captured or the user cancelled).
    bool render();

    bool isRunning() const { return m_active; }
    bool hasImage() const { return m_hasImage; }
    bool isCancelled() const { return m_cancelled; }
    const std::string& lastError() const { return m_error; }

    const std::vector<unsigned char>& imagePixels() const { return m_imagePixels; }
    const std::vector<unsigned char>& imagePng() const { return m_imagePng; }
    int imageWidth() const { return m_imageWidth; }
    int imageHeight() const { return m_imageHeight; }

    // Discards the image and the session state.
    void reset();

private:
    HWND m_owner{nullptr};
    bool m_active{false};
    bool m_hasImage{false};
    bool m_cancelled{false};
    std::string m_error;

    std::vector<unsigned char> m_imagePixels;
    std::vector<unsigned char> m_imagePng;
    int m_imageWidth{0};
    int m_imageHeight{0};

    // Selection rectangle in Assistant-window client coordinates.
    bool m_dragging{false};
    int m_startX{0};
    int m_startY{0};
};

// Process-wide overlay instance.
extern CaptureOverlay g_captureOverlay;

} // namespace answered
