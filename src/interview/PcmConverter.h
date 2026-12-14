#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace answered::interview {

// Streaming converter from a WASAPI mix format (float32 or int16, any rate,
// any channel count) to 16 kHz mono int16 PCM, the format expected by speech
// recognition models.
//
// Stateful: fractional resampling position and the previous sample are carried
// across blocks so chunk boundaries are seamless. Pure and unit-testable.
class PcmConverter
{
public:
    static constexpr int kTargetSampleRate = 16000;

    void configure(int sourceSampleRate, int channels, bool sourceIsFloat32);
    bool configured() const { return m_sourceRate > 0 && m_channels > 0; }

    std::vector<int16_t> convertFloat(const float* interleaved, size_t frameCount);
    std::vector<int16_t> convertInt16(const int16_t* interleaved, size_t frameCount);

    // Expected output sample count for a block of `frames` source frames.
    size_t outputSampleCount(size_t frames) const;

    static int16_t clampToInt16(float value);

private:
    std::vector<float> toMonoFloat(const float* interleaved, size_t frames) const;
    std::vector<float> toMonoFloat(const int16_t* interleaved, size_t frames) const;
    std::vector<int16_t> resample(const std::vector<float>& mono);

    int m_sourceRate{0};
    int m_channels{0};
    bool m_sourceIsFloat32{true};
    double m_position{0.0}; // next output position, relative to the next block
};

} // namespace answered::interview
