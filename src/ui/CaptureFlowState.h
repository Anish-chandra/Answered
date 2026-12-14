#pragma once

// Pure capture-flow state machine shared by the Assistant UI and the
// automated tests. Enforces the required user flow:
//
//   Capture -> Preview -> Confirm -> Attach -> Ask -> Send
//
// In particular, an image can never become sendable without an explicit
// confirm followed by an explicit send request. No Windows or ImGui
// dependency so the rules can be tested headlessly.

namespace answered {

enum class CaptureFlow
{
    Idle,       // no capture session
    Selecting,  // overlay is visible, waiting for a valid region
    Preview,    // image captured, waiting for Retake / Confirm / Cancel
    Attached,   // confirmed into the composer attachment set
    Cancelled   // discarded; no attachment exists
};

class CaptureFlowState
{
public:
    CaptureFlow flow() const { return m_flow; }

    bool hasAttachment() const { return m_flow == CaptureFlow::Attached; }

    // True only after an explicit send request while an attachment exists.
    bool sendRequested() const { return m_sendRequested; }

    void begin()
    {
        m_flow = CaptureFlow::Selecting;
        m_sendRequested = false;
    }

    // A selection only advances to Preview when it is valid.
    bool selectRegion(int width, int height)
    {
        if (m_flow != CaptureFlow::Selecting) {
            return false;
        }
        if (width <= 0 || height <= 0) {
            return false;
        }
        m_flow = CaptureFlow::Preview;
        return true;
    }

    // Discards the pending capture and returns to selection.
    void retake()
    {
        if (m_flow == CaptureFlow::Preview || m_flow == CaptureFlow::Attached) {
            m_flow = CaptureFlow::Selecting;
            m_sendRequested = false;
        }
    }

    // Confirms the preview into an attachment. Never sends.
    bool confirm()
    {
        if (m_flow != CaptureFlow::Preview) {
            return false;
        }
        m_flow = CaptureFlow::Attached;
        return true;
    }

    // Cancels the session. Any attachment reference is dropped and a pending
    // send request is cleared.
    void cancel()
    {
        m_flow = CaptureFlow::Cancelled;
        m_sendRequested = false;
    }

    // Explicit user send. Only succeeds with a confirmed attachment.
    bool requestSend()
    {
        if (m_flow != CaptureFlow::Attached) {
            return false;
        }
        m_sendRequested = true;
        return true;
    }

    // Called once the request has been handed to the engine.
    void consumeSend()
    {
        if (m_sendRequested) {
            m_sendRequested = false;
        }
    }

    void reset()
    {
        m_flow = CaptureFlow::Idle;
        m_sendRequested = false;
    }

private:
    CaptureFlow m_flow{CaptureFlow::Idle};
    bool m_sendRequested{false};
};

} // namespace answered
