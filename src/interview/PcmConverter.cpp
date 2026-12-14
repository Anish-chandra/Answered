#include "interview/PcmConverter.h"

#include <algorithm>
#include <cmath>

namespace answered::interview {

namespace {
constexpr float kInt16Scale = 32767.0f;
}

void PcmConverter::configure(int sourceSampleRate, int channels, bool sourceIsFloat32)
{
    m_sourceRate = sourceSampleRate;
    m_channels = channels;
    m_sourceIsFloat32 = sourceIsFloat32;
    m_position = 0.0;
}

int16_t PcmConverter::clampToInt16(float value)
{
    if (value >= 1.0f) {
        return 32767;
    }
    if (value <= -1.0f) {
        return -32768;
    }
    return static_cast<int16_t>(std::lround(static_cast<double>(value) * kInt16Scale));
}

std::vector<float> PcmConverter::toMonoFloat(const float* interleaved, size_t frames) const
{
    std::vector<float> mono(frames, 0.0f);
    for (size_t frame = 0; frame < frames; ++frame) {
        float sum = 0.0f;
        for (int channel = 0; channel < m_channels; ++channel) {
            sum += interleaved[frame * static_cast<size_t>(m_channels) +
                               static_cast<size_t>(channel)];
        }
        mono[frame] = sum / static_cast<float>(m_channels);
    }
    return mono;
}

std::vector<float> PcmConverter::toMonoFloat(const int16_t* interleaved, size_t frames) const
{
    std::vector<float> mono(frames, 0.0f);
    for (size_t frame = 0; frame < frames; ++frame) {
        float sum = 0.0f;
        for (int channel = 0; channel < m_channels; ++channel) {
            sum += static_cast<float>(interleaved[frame * static_cast<size_t>(m_channels) +
                                                  static_cast<size_t>(channel)]) / kInt16Scale;
        }
        mono[frame] = sum / static_cast<float>(m_channels);
    }
    return mono;
}

std::vector<int16_t> PcmConverter::resample(const std::vector<float>& mono)
{
    std::vector<int16_t> out;
    if (mono.empty()) {
        return out;
    }
    const double step = static_cast<double>(m_sourceRate) / kTargetSampleRate;
    double position = m_position;
    out.reserve(static_cast<size_t>(static_cast<double>(mono.size()) / step) + 2);
    while (position < static_cast<double>(mono.size())) {
        const size_t index = static_cast<size_t>(position);
        const float fraction = static_cast<float>(position - static_cast<double>(index));
        const float a = mono[index];
        const float b = (index + 1 < mono.size()) ? mono[index + 1] : a;
        out.push_back(clampToInt16(a + (b - a) * fraction));
        position += step;
    }
    // Carry the fractional position into the next block.
    m_position = position - static_cast<double>(mono.size());
    return out;
}

std::vector<int16_t> PcmConverter::convertFloat(const float* interleaved, size_t frameCount)
{
    if (interleaved == nullptr || frameCount == 0 || !configured()) {
        return {};
    }
    return resample(toMonoFloat(interleaved, frameCount));
}

std::vector<int16_t> PcmConverter::convertInt16(const int16_t* interleaved, size_t frameCount)
{
    if (interleaved == nullptr || frameCount == 0 || !configured()) {
        return {};
    }
    return resample(toMonoFloat(interleaved, frameCount));
}

size_t PcmConverter::outputSampleCount(size_t frames) const
{
    if (m_sourceRate <= 0) {
        return 0;
    }
    return static_cast<size_t>(static_cast<double>(frames) * kTargetSampleRate /
                               static_cast<double>(m_sourceRate));
}

} // namespace answered::interview
