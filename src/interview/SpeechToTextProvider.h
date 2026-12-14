#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "interview/InterviewTypes.h"

namespace answered::interview {

// Status shown in the Interview UI: which engine is active and whether it is
// local. A cloud engine is never selected silently.
struct SttStatus
{
    std::string engineId;
    std::string engineName;
    bool local{true};
    bool available{false};
    std::string message;
};

// Speech-to-text provider contract.
//
// Audio is fed as 16 kHz mono int16 PCM chunks. Implementations are called from
// audio worker threads and polled from the UI thread, so feedAudio() must be
// thread-safe and results are returned through the internal queue.
class SpeechToTextProvider
{
public:
    virtual ~SpeechToTextProvider() = default;

    virtual const char* id() const = 0;
    virtual const char* displayName() const = 0;
    virtual bool isLocal() const = 0;

    // Starts the engine (may spawn a worker process). Returns false with a
    // user-facing reason when the engine or its model is unavailable.
    virtual bool initialize(std::string* error) = 0;
    virtual bool available() const = 0;
    virtual SttStatus status() const = 0;

    virtual void feedAudio(Speaker speaker, const int16_t* samples, size_t count) = 0;

    // Drains pending partial/final chunks (UI thread).
    virtual void poll(std::vector<TranscriptChunk>* out) = 0;

    virtual void reset() = 0;
    virtual void shutdown() = 0;
};

} // namespace answered::interview
