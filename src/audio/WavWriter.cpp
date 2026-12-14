#include "audio/WavWriter.h"

#include <cstring>

namespace answered::audio {

namespace {

void appendLittleEndian16(std::vector<unsigned char>& out, uint16_t value)
{
    out.push_back(static_cast<unsigned char>(value & 0xFF));
    out.push_back(static_cast<unsigned char>((value >> 8) & 0xFF));
}

void appendLittleEndian32(std::vector<unsigned char>& out, uint32_t value)
{
    out.push_back(static_cast<unsigned char>(value & 0xFF));
    out.push_back(static_cast<unsigned char>((value >> 8) & 0xFF));
    out.push_back(static_cast<unsigned char>((value >> 16) & 0xFF));
    out.push_back(static_cast<unsigned char>((value >> 24) & 0xFF));
}

uint16_t read16(const std::vector<unsigned char>& data, size_t offset)
{
    return static_cast<uint16_t>(data[offset]) |
           static_cast<uint16_t>(static_cast<uint16_t>(data[offset + 1]) << 8);
}

uint32_t read32(const std::vector<unsigned char>& data, size_t offset)
{
    return static_cast<uint32_t>(data[offset]) |
           (static_cast<uint32_t>(data[offset + 1]) << 8) |
           (static_cast<uint32_t>(data[offset + 2]) << 16) |
           (static_cast<uint32_t>(data[offset + 3]) << 24);
}

} // namespace

std::vector<unsigned char> makeWavPcm16(const std::vector<int16_t>& samples,
                                       uint32_t sampleRate)
{
    const uint32_t dataBytes = static_cast<uint32_t>(samples.size() * sizeof(int16_t));
    const uint16_t channels = 1;
    const uint16_t bitsPerSample = 16;
    const uint16_t blockAlign = channels * bitsPerSample / 8;
    const uint32_t byteRate = sampleRate * blockAlign;

    std::vector<unsigned char> wav;
    wav.reserve(44 + dataBytes);

    // RIFF header
    wav.push_back('R'); wav.push_back('I'); wav.push_back('F'); wav.push_back('F');
    appendLittleEndian32(wav, 36 + dataBytes); // chunk size
    wav.push_back('W'); wav.push_back('A'); wav.push_back('V'); wav.push_back('E');

    // fmt chunk
    wav.push_back('f'); wav.push_back('m'); wav.push_back('t'); wav.push_back(' ');
    appendLittleEndian32(wav, 16);            // subchunk size
    appendLittleEndian16(wav, 1);             // PCM format
    appendLittleEndian16(wav, channels);
    appendLittleEndian32(wav, sampleRate);
    appendLittleEndian32(wav, byteRate);
    appendLittleEndian16(wav, blockAlign);
    appendLittleEndian16(wav, bitsPerSample);

    // data chunk
    wav.push_back('d'); wav.push_back('a'); wav.push_back('t'); wav.push_back('a');
    appendLittleEndian32(wav, dataBytes);
    for (int16_t sample : samples) {
        appendLittleEndian16(wav, static_cast<uint16_t>(sample));
    }
    return wav;
}

WavInfo readWavInfo(const std::vector<unsigned char>& wav)
{
    WavInfo info;
    if (wav.size() < 44) {
        return info;
    }
    if (std::memcmp(wav.data(), "RIFF", 4) != 0 ||
        std::memcmp(wav.data() + 8, "WAVE", 4) != 0 ||
        std::memcmp(wav.data() + 12, "fmt ", 4) != 0 ||
        std::memcmp(wav.data() + 36, "data", 4) != 0) {
        return info;
    }
    info.riffSize = read32(wav, 4);
    info.channels = read16(wav, 22);
    info.sampleRate = read32(wav, 24);
    info.bitsPerSample = read16(wav, 34);
    info.dataBytes = read32(wav, 40);
    info.valid = read16(wav, 20) == 1 &&
        info.channels > 0 &&
        info.bitsPerSample == 16 &&
        info.dataBytes + 44 == wav.size();
    return info;
}

} // namespace answered::audio
