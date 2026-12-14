#pragma once

#include <cstdint>
#include <vector>

namespace answered::audio {

// Header fields parsed back from a WAV buffer (validation and tests).
struct WavInfo
{
    bool valid{false};
    uint32_t sampleRate{0};
    uint16_t channels{0};
    uint16_t bitsPerSample{0};
    uint32_t dataBytes{0};
    uint32_t riffSize{0};
};

// Builds a canonical 44-byte RIFF/WAVE PCM16 mono buffer.
std::vector<unsigned char> makeWavPcm16(const std::vector<int16_t>& samples,
                                       uint32_t sampleRate = 16000);

// Parses and validates the header of a PCM16 WAV buffer.
WavInfo readWavInfo(const std::vector<unsigned char>& wav);

} // namespace answered::audio
