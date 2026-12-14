#pragma once

#include <string>
#include <windows.h>

namespace answered {

// Convert a wide string (UTF-16) to a narrow UTF-8 string.
// Uses WideCharToMultiByte for correct Unicode conversion.
// Returns empty string on failure.
inline std::string to_utf8(const std::wstring& wide)
{
    if (wide.empty()) {
        return {};
    }

    // Determine required buffer size
    int size = ::WideCharToMultiByte(
        CP_UTF8,
        0,
        wide.c_str(),
        static_cast<int>(wide.size()),
        nullptr,
        0,
        nullptr,
        nullptr
    );
    if (size <= 0) {
        return {};
    }

    std::string narrow(size, '\0');
    ::WideCharToMultiByte(
        CP_UTF8,
        0,
        wide.c_str(),
        static_cast<int>(wide.size()),
        narrow.data(),
        size,
        nullptr,
        nullptr
    );
    return narrow;
}

// Convert a narrow UTF-8 string to a wide string (UTF-16).
// Uses MultiByteToWideChar for correct Unicode conversion.
inline std::wstring from_utf8(const std::string& narrow)
{
    if (narrow.empty()) {
        return {};
    }

    // Determine required buffer size
    int size = ::MultiByteToWideChar(
        CP_UTF8,
        0,
        narrow.c_str(),
        static_cast<int>(narrow.size()),
        nullptr,
        0
    );
    if (size <= 0) {
        return {};
    }

    std::wstring wide(size, L'\0');
    ::MultiByteToWideChar(
        CP_UTF8,
        0,
        narrow.c_str(),
        static_cast<int>(narrow.size()),
        wide.data(),
        size
    );
    return wide;
}

} // namespace answered