#pragma once

// Pure image sniffing and dimension parsing used by the attachment pipeline.
// No Windows or ImGui dependency so it can be tested headlessly.
//
// The MIME type is always derived from the actual bytes (magic numbers), never
// from the file extension alone, so a renamed file cannot masquerade as an
// image and an image cannot be sent with the wrong media type.

#include <cstdint>
#include <string>
#include <vector>

namespace answered {

enum class ImageFormat
{
    Unknown,
    Png,
    Jpeg,
    Bmp,
    Webp
};

inline const char* imageMimeType(ImageFormat format)
{
    switch (format) {
    case ImageFormat::Png:  return "image/png";
    case ImageFormat::Jpeg: return "image/jpeg";
    case ImageFormat::Bmp:  return "image/bmp";
    case ImageFormat::Webp: return "image/webp";
    case ImageFormat::Unknown: break;
    }
    return "";
}

inline bool isSupportedImageMime(const std::string& mime)
{
    return mime == "image/png" || mime == "image/jpeg" ||
           mime == "image/bmp" || mime == "image/webp";
}

inline ImageFormat detectImageFormat(const std::vector<unsigned char>& bytes)
{
    const size_t size = bytes.size();
    if (size >= 8 && bytes[0] == 0x89 && bytes[1] == 0x50 && bytes[2] == 0x4E &&
        bytes[3] == 0x47 && bytes[4] == 0x0D && bytes[5] == 0x0A &&
        bytes[6] == 0x1A && bytes[7] == 0x0A) {
        return ImageFormat::Png;
    }
    if (size >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF) {
        return ImageFormat::Jpeg;
    }
    if (size >= 2 && bytes[0] == 'B' && bytes[1] == 'M') {
        return ImageFormat::Bmp;
    }
    if (size >= 12 && bytes[0] == 'R' && bytes[1] == 'I' && bytes[2] == 'F' &&
        bytes[3] == 'F' && bytes[8] == 'W' && bytes[9] == 'E' &&
        bytes[10] == 'B' && bytes[11] == 'P') {
        return ImageFormat::Webp;
    }
    return ImageFormat::Unknown;
}

namespace detail {

inline uint32_t readBigEndian32(const std::vector<unsigned char>& bytes, size_t offset)
{
    return (static_cast<uint32_t>(bytes[offset]) << 24) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 16) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 8) |
           static_cast<uint32_t>(bytes[offset + 3]);
}

inline uint32_t readLittleEndian24(const std::vector<unsigned char>& bytes, size_t offset)
{
    return static_cast<uint32_t>(bytes[offset]) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16);
}

inline uint32_t readLittleEndian32(const std::vector<unsigned char>& bytes, size_t offset)
{
    return static_cast<uint32_t>(bytes[offset]) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<uint32_t>(bytes[offset + 3]) << 24);
}

inline bool parsePngDimensions(const std::vector<unsigned char>& bytes, int* width, int* height)
{
    // 8-byte signature, 4-byte length, "IHDR", then width/height.
    if (bytes.size() < 24) {
        return false;
    }
    const uint32_t w = readBigEndian32(bytes, 16);
    const uint32_t h = readBigEndian32(bytes, 20);
    if (w == 0 || h == 0) {
        return false;
    }
    *width = static_cast<int>(w);
    *height = static_cast<int>(h);
    return true;
}

inline bool parseJpegDimensions(const std::vector<unsigned char>& bytes, int* width, int* height)
{
    size_t offset = 2; // skip SOI
    while (offset + 4 <= bytes.size()) {
        if (bytes[offset] != 0xFF) {
            ++offset;
            continue;
        }
        const unsigned char marker = bytes[offset + 1];
        offset += 2;
        if (marker == 0xD8 || marker == 0xD9 || (marker >= 0xD0 && marker <= 0xD7)) {
            continue;
        }
        if (offset + 2 > bytes.size()) {
            return false;
        }
        const size_t segmentLength =
            (static_cast<size_t>(bytes[offset]) << 8) | bytes[offset + 1];
        if (segmentLength < 2 || offset + segmentLength > bytes.size()) {
            return false;
        }
        const bool isStartOfFrame =
            marker >= 0xC0 && marker <= 0xCF &&
            marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
        if (isStartOfFrame) {
            if (segmentLength < 7) {
                return false;
            }
            const int h = (static_cast<int>(bytes[offset + 3]) << 8) | bytes[offset + 4];
            const int w = (static_cast<int>(bytes[offset + 5]) << 8) | bytes[offset + 6];
            if (w <= 0 || h <= 0) {
                return false;
            }
            *width = w;
            *height = h;
            return true;
        }
        offset += segmentLength;
    }
    return false;
}

inline bool parseBmpDimensions(const std::vector<unsigned char>& bytes, int* width, int* height)
{
    if (bytes.size() < 26) {
        return false;
    }
    const uint32_t dibSize = readLittleEndian32(bytes, 14);
    if (dibSize == 12) {
        // BITMAPCOREHEADER: 16-bit unsigned dimensions.
        const int w = static_cast<int>(bytes[18] | (bytes[19] << 8));
        const int h = static_cast<int>(bytes[20] | (bytes[21] << 8));
        if (w <= 0 || h <= 0) {
            return false;
        }
        *width = w;
        *height = h;
        return true;
    }
    if (dibSize >= 40) {
        const int32_t w = static_cast<int32_t>(readLittleEndian32(bytes, 18));
        const int32_t h = static_cast<int32_t>(readLittleEndian32(bytes, 22));
        if (w == 0 || h == 0) {
            return false;
        }
        *width = w < 0 ? -w : w;
        *height = h < 0 ? -h : h;
        return true;
    }
    return false;
}

inline bool parseWebpDimensions(const std::vector<unsigned char>& bytes, int* width, int* height)
{
    if (bytes.size() < 30) {
        return false;
    }
    const char c0 = static_cast<char>(bytes[12]);
    const char c1 = static_cast<char>(bytes[13]);
    const char c2 = static_cast<char>(bytes[14]);
    const char c3 = static_cast<char>(bytes[15]);
    if (c0 == 'V' && c1 == 'P' && c2 == '8' && c3 == 'X') {
        const uint32_t w = readLittleEndian24(bytes, 24) + 1;
        const uint32_t h = readLittleEndian24(bytes, 27) + 1;
        if (w == 0 || h == 0) {
            return false;
        }
        *width = static_cast<int>(w);
        *height = static_cast<int>(h);
        return true;
    }
    if (c0 == 'V' && c1 == 'P' && c2 == '8' && c3 == ' ') {
        if (bytes.size() < 30 || bytes[23] != 0x9D || bytes[24] != 0x01 || bytes[25] != 0x2A) {
            return false;
        }
        const uint32_t w = (static_cast<uint32_t>(bytes[26]) |
                            (static_cast<uint32_t>(bytes[27]) << 8)) & 0x3FFF;
        const uint32_t h = (static_cast<uint32_t>(bytes[28]) |
                            (static_cast<uint32_t>(bytes[29]) << 8)) & 0x3FFF;
        if (w == 0 || h == 0) {
            return false;
        }
        *width = static_cast<int>(w);
        *height = static_cast<int>(h);
        return true;
    }
    if (c0 == 'V' && c1 == 'P' && c2 == '8' && c3 == 'L') {
        if (bytes.size() < 25 || bytes[20] != 0x2F) {
            return false;
        }
        const uint32_t b0 = bytes[21];
        const uint32_t b1 = bytes[22];
        const uint32_t b2 = bytes[23];
        const uint32_t b3 = bytes[24];
        const uint32_t w = 1 + (b0 | ((b1 & 0x3F) << 8));
        const uint32_t h = 1 + (((b1 >> 6) | (b2 << 2) | ((b3 & 0x0F) << 10)));
        *width = static_cast<int>(w);
        *height = static_cast<int>(h);
        return true;
    }
    return false;
}

} // namespace detail

// Reads the intrinsic dimensions of a recognized image. Returns false when
// the bytes are not a valid image of the expected format.
inline bool readImageDimensions(ImageFormat format,
                                const std::vector<unsigned char>& bytes,
                                int* width, int* height)
{
    if (width == nullptr || height == nullptr) {
        return false;
    }
    *width = 0;
    *height = 0;
    switch (format) {
    case ImageFormat::Png:  return detail::parsePngDimensions(bytes, width, height);
    case ImageFormat::Jpeg: return detail::parseJpegDimensions(bytes, width, height);
    case ImageFormat::Bmp:  return detail::parseBmpDimensions(bytes, width, height);
    case ImageFormat::Webp: return detail::parseWebpDimensions(bytes, width, height);
    case ImageFormat::Unknown: break;
    }
    return false;
}

} // namespace answered
