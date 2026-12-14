#pragma once

// Pure encoding helpers for image request payloads. No Windows or ImGui
// dependency so the encoding can be tested headlessly.

#include <cstddef>
#include <string>
#include <vector>

#include "core/ImageData.h"

namespace answered::ai {

// Hard limits applied before any image reaches a provider request.
constexpr size_t kMaxImageBytes = 5ull * 1024ull * 1024ull; // 5 MiB per image
constexpr size_t kMaxImagesPerRequest = 4;

inline bool validateImagePayload(const std::string& mimeType, size_t byteCount,
                                 std::string* error)
{
    if (byteCount == 0) {
        if (error != nullptr) *error = "The image is empty.";
        return false;
    }
    if (byteCount > kMaxImageBytes) {
        if (error != nullptr) *error = "The image exceeds the 5 MiB limit.";
        return false;
    }
    if (!isSupportedImageMime(mimeType)) {
        if (error != nullptr) *error = "Unsupported image type: " + mimeType;
        return false;
    }
    return true;
}

inline std::string base64Encode(const unsigned char* data, size_t size)
{
    static const char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    if (data == nullptr || size == 0) {
        return encoded;
    }
    encoded.reserve(((size + 2) / 3) * 4);

    size_t index = 0;
    while (index + 3 <= size) {
        const unsigned int chunk =
            (static_cast<unsigned int>(data[index]) << 16) |
            (static_cast<unsigned int>(data[index + 1]) << 8) |
            static_cast<unsigned int>(data[index + 2]);
        encoded.push_back(alphabet[(chunk >> 18) & 0x3F]);
        encoded.push_back(alphabet[(chunk >> 12) & 0x3F]);
        encoded.push_back(alphabet[(chunk >> 6) & 0x3F]);
        encoded.push_back(alphabet[chunk & 0x3F]);
        index += 3;
    }

    const size_t remaining = size - index;
    if (remaining == 1) {
        const unsigned int chunk = static_cast<unsigned int>(data[index]) << 16;
        encoded.push_back(alphabet[(chunk >> 18) & 0x3F]);
        encoded.push_back(alphabet[(chunk >> 12) & 0x3F]);
        encoded.push_back('=');
        encoded.push_back('=');
    } else if (remaining == 2) {
        const unsigned int chunk =
            (static_cast<unsigned int>(data[index]) << 16) |
            (static_cast<unsigned int>(data[index + 1]) << 8);
        encoded.push_back(alphabet[(chunk >> 18) & 0x3F]);
        encoded.push_back(alphabet[(chunk >> 12) & 0x3F]);
        encoded.push_back(alphabet[(chunk >> 6) & 0x3F]);
        encoded.push_back('=');
    }
    return encoded;
}

inline std::string base64Encode(const std::vector<unsigned char>& data)
{
    return base64Encode(data.data(), data.size());
}

// data:<mime>;base64,<payload> as used by OpenAI-compatible APIs.
inline std::string imageDataUrl(const std::string& mimeType,
                               const std::vector<unsigned char>& bytes)
{
    return "data:" + mimeType + ";base64," + base64Encode(bytes);
}

} // namespace answered::ai
