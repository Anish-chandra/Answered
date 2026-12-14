#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace answered::audio {

// RMS voice-activity segmentation of 16 kHz mono int16 PCM.
struct SegmentationConfig
{
    int silenceMs{1800};   // flush after this much silence (1.0/1.8/2.5/3.5 selectable)
    int maxUtteranceMs{30000};
    size_t maxBufferSamples{16000u * 60u}; // hard memory cap (60 s)
    float energyThreshold{0.012f};         // RMS threshold in normalized units
    int minSpeechMs{150};                 // reject blips
};

struct Utterance
{
    std::vector<int16_t> samples; // 16 kHz mono
    uint64_t startMs{0};
    uint64_t endMs{0};
    bool truncated{false};
};

// Streaming segmenter. Not thread-safe: one instance per audio source,
// used only by that source's worker or by the UI thread.
class UtteranceSegmenter
{
public:
    explicit UtteranceSegmenter(SegmentationConfig config = {});

    void configure(const SegmentationConfig& config);
    const SegmentationConfig& config() const { return m_config; }

    // Feeds a chunk; timestampMs is when the first sample was captured.
    // Completed utterances are appended to `out`.
    void feed(const int16_t* samples, size_t count, uint64_t timestampMs,
              std::vector<Utterance>* out);

    // Emits the pending speech as a final utterance.
    void flush(std::vector<Utterance>* out);

    // Drops pending speech without emitting it.
    void discard();

    bool speaking() const { return m_speaking; }

    static double rms(const int16_t* samples, size_t count);

private:
    void emit(std::vector<Utterance>* out, uint64_t endMs, bool truncated);

    SegmentationConfig m_config;
    std::vector<int16_t> m_buffer;
    bool m_speaking{false};
    bool m_truncated{false};
    uint64_t m_startMs{0};
    uint64_t m_lastVoiceMs{0};
};

} // namespace answered::audio
