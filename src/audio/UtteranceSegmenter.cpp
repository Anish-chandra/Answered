#include "audio/UtteranceSegmenter.h"

#include <algorithm>
#include <cmath>

namespace answered::audio {

namespace {
constexpr uint32_t kSampleRate = 16000;

uint64_t samplesToMs(size_t samples)
{
    return static_cast<uint64_t>(samples) * 1000u / kSampleRate;
}
} // namespace

UtteranceSegmenter::UtteranceSegmenter(SegmentationConfig config)
    : m_config(config)
{
}

void UtteranceSegmenter::configure(const SegmentationConfig& config)
{
    m_config = config;
    if (m_config.maxBufferSamples == 0) {
        m_config.maxBufferSamples = 16000u * 60u;
    }
    if (m_config.silenceMs < 100) {
        m_config.silenceMs = 100;
    }
    if (m_config.maxUtteranceMs < 500) {
        m_config.maxUtteranceMs = 500;
    }
}

double UtteranceSegmenter::rms(const int16_t* samples, size_t count)
{
    if (samples == nullptr || count == 0) {
        return 0.0;
    }
    double sum = 0.0;
    for (size_t i = 0; i < count; ++i) {
        const double value = static_cast<double>(samples[i]) / 32768.0;
        sum += value * value;
    }
    return std::sqrt(sum / static_cast<double>(count));
}

void UtteranceSegmenter::emit(std::vector<Utterance>* out, uint64_t endMs,
                              bool truncated)
{
    if (out != nullptr && !m_buffer.empty()) {
        Utterance utterance;
        utterance.startMs = m_startMs;
        utterance.endMs = endMs;
        utterance.truncated = truncated;
        utterance.samples = std::move(m_buffer);
        out->push_back(std::move(utterance));
    }
    m_buffer.clear();
    m_speaking = false;
    m_truncated = false;
}

void UtteranceSegmenter::feed(const int16_t* samples, size_t count,
                              uint64_t timestampMs, std::vector<Utterance>* out)
{
    if (samples == nullptr || count == 0) {
        return;
    }
    const uint64_t durationMs = samplesToMs(count);
    const bool voiced = rms(samples, count) >= m_config.energyThreshold;

    if (!m_speaking) {
        if (!voiced) {
            return; // ignore leading silence
        }
        m_speaking = true;
        m_startMs = timestampMs;
        m_lastVoiceMs = timestampMs;
        m_truncated = false;
        m_buffer.clear();
    }

    if (voiced) {
        m_lastVoiceMs = timestampMs + durationMs;
    }

    // Append in bounded pieces.
    size_t offset = 0;
    while (offset < count) {
        const size_t room = m_config.maxBufferSamples - m_buffer.size();
        if (room == 0) {
            m_truncated = true;
            emit(out, m_lastVoiceMs, true);
            // Continue with a fresh utterance if the stream is still voiced.
            if (!voiced) {
                return;
            }
            m_speaking = true;
            m_startMs = timestampMs + static_cast<uint64_t>(offset) * 1000u / kSampleRate;
            m_lastVoiceMs = m_startMs;
            continue;
        }
        const size_t take = std::min(room, count - offset);
        m_buffer.insert(m_buffer.end(), samples + offset, samples + offset + take);
        offset += take;

        const uint64_t bufferedMs = samplesToMs(m_buffer.size());
        if (bufferedMs >= static_cast<uint64_t>(m_config.maxUtteranceMs)) {
            m_truncated = true;
            emit(out, timestampMs + samplesToMs(offset), true);
            if (!voiced) {
                return;
            }
            m_speaking = true;
            m_startMs = timestampMs + samplesToMs(offset);
            m_lastVoiceMs = m_startMs;
        }
    }

    if (!voiced) {
        const uint64_t chunkEnd = timestampMs + durationMs;
        if (chunkEnd >= m_lastVoiceMs &&
            chunkEnd - m_lastVoiceMs >= static_cast<uint64_t>(m_config.silenceMs)) {
            const uint64_t speechMs = m_lastVoiceMs - m_startMs;
            if (speechMs >= static_cast<uint64_t>(m_config.minSpeechMs)) {
                emit(out, m_lastVoiceMs, m_truncated);
            } else {
                discard();
            }
        }
    }
}

void UtteranceSegmenter::flush(std::vector<Utterance>* out)
{
    if (!m_speaking || m_buffer.empty()) {
        discard();
        return;
    }
    const uint64_t speechMs = m_lastVoiceMs > m_startMs ? m_lastVoiceMs - m_startMs : 0;
    if (speechMs >= static_cast<uint64_t>(m_config.minSpeechMs)) {
        emit(out, m_lastVoiceMs, m_truncated);
    } else {
        discard();
    }
}

void UtteranceSegmenter::discard()
{
    m_buffer.clear();
    m_speaking = false;
    m_truncated = false;
    m_startMs = 0;
    m_lastVoiceMs = 0;
}

} // namespace answered::audio
