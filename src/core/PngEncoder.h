#pragma once

// Minimal, dependency-free PNG encoder for captured screenshots.
//
// Produces a valid 8-bit RGBA PNG using stored (uncompressed) DEFLATE blocks.
// The output is larger than a compressed PNG but decodes with any PNG reader
// and keeps the encoder small, deterministic and testable. No Windows or
// ImGui dependency.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace answered {

namespace png_detail {

inline uint32_t crc32(const unsigned char* data, size_t size, uint32_t crc = 0xFFFFFFFFu)
{
    static uint32_t table[256];
    static bool initialized = false;
    if (!initialized) {
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            table[n] = c;
        }
        initialized = true;
    }
    for (size_t i = 0; i < size; ++i) {
        crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    }
    return crc;
}

inline uint32_t adler32(const unsigned char* data, size_t size)
{
    uint32_t a = 1;
    uint32_t b = 0;
    for (size_t i = 0; i < size; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

inline void appendBigEndian32(std::vector<unsigned char>& out, uint32_t value)
{
    out.push_back(static_cast<unsigned char>((value >> 24) & 0xFF));
    out.push_back(static_cast<unsigned char>((value >> 16) & 0xFF));
    out.push_back(static_cast<unsigned char>((value >> 8) & 0xFF));
    out.push_back(static_cast<unsigned char>(value & 0xFF));
}

inline void appendChunk(std::vector<unsigned char>& out, const char type[4],
                        const std::vector<unsigned char>& data)
{
    appendBigEndian32(out, static_cast<uint32_t>(data.size()));
    const size_t crcStart = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    const uint32_t crc = png_detail::crc32(out.data() + crcStart, 4 + data.size()) ^ 0xFFFFFFFFu;
    appendBigEndian32(out, crc);
}

} // namespace png_detail

// Encodes a top-down 32-bit BGRA buffer (as returned by GDI GetDIBits with a
// negative height) as an RGBA PNG. Returns an empty vector for invalid input.
inline std::vector<unsigned char> encodePngFromBgra(int width, int height,
                                                   const unsigned char* bgra)
{
    if (width <= 0 || height <= 0 || bgra == nullptr) {
        return {};
    }

    // Raw scanlines: filter byte 0 + RGBA pixels.
    const size_t stride = static_cast<size_t>(width) * 4;
    std::vector<unsigned char> raw;
    raw.reserve((stride + 1) * static_cast<size_t>(height));
    for (int y = 0; y < height; ++y) {
        raw.push_back(0); // filter: None
        const unsigned char* row = bgra + static_cast<size_t>(y) * stride;
        for (int x = 0; x < width; ++x) {
            raw.push_back(row[x * 4 + 2]); // R
            raw.push_back(row[x * 4 + 1]); // G
            raw.push_back(row[x * 4 + 0]); // B
            raw.push_back(row[x * 4 + 3]); // A
        }
    }

    // zlib stream: header + stored DEFLATE blocks + Adler-32.
    std::vector<unsigned char> zlib;
    zlib.reserve(raw.size() + raw.size() / 65535 * 5 + 16);
    zlib.push_back(0x78);
    zlib.push_back(0x01);
    size_t offset = 0;
    while (offset < raw.size()) {
        const size_t blockSize = std::min<size_t>(65535, raw.size() - offset);
        const bool finalBlock = (offset + blockSize) >= raw.size();
        zlib.push_back(finalBlock ? 0x01 : 0x00);
        zlib.push_back(static_cast<unsigned char>(blockSize & 0xFF));
        zlib.push_back(static_cast<unsigned char>((blockSize >> 8) & 0xFF));
        zlib.push_back(static_cast<unsigned char>((~blockSize) & 0xFF));
        zlib.push_back(static_cast<unsigned char>(((~blockSize) >> 8) & 0xFF));
        zlib.insert(zlib.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset),
                    raw.begin() + static_cast<std::ptrdiff_t>(offset + blockSize));
        offset += blockSize;
    }
    png_detail::appendBigEndian32(zlib, png_detail::adler32(raw.data(), raw.size()));

    std::vector<unsigned char> png;
    static const unsigned char signature[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    png.insert(png.end(), signature, signature + 8);

    std::vector<unsigned char> ihdr;
    png_detail::appendBigEndian32(ihdr, static_cast<uint32_t>(width));
    png_detail::appendBigEndian32(ihdr, static_cast<uint32_t>(height));
    ihdr.push_back(8); // bit depth
    ihdr.push_back(6); // color type: RGBA
    ihdr.push_back(0); // compression
    ihdr.push_back(0); // filter
    ihdr.push_back(0); // interlace
    png_detail::appendChunk(png, "IHDR", ihdr);
    png_detail::appendChunk(png, "IDAT", zlib);
    png_detail::appendChunk(png, "IEND", {});
    return png;
}

} // namespace answered
