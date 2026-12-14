#pragma once

namespace answered {

// Platform IDs for the 134 platform database
// These correspond to the platform names in platforms.json

// Core platforms
inline const wchar_t* PlatformIdWindows10 = L"windows-10";
inline const wchar_t* PlatformIdWindows11 = L"windows-11";
inline const wchar_t* PlatformIdLinux = L"linux";
inline const wchar_t* PlatformIdMacOS = L"macos";

// CPU architectures
inline const wchar_t* PlatformIdX86 = L"x86";
inline const wchar_t* PlatformIdX64 = L"x64";
inline const wchar_t* PlatformIdARM = L"arm";
inline const wchar_t* PlatformIdARM64 = L"arm64";

// GPU/vendor platforms
inline const wchar_t* PlatformIdNvidia = L"nvidia";
inline const wchar_t* PlatformIdAmd = L"amd";
inline const wchar_t* PlatformIdIntel = L"intel";

// Browser platforms
inline const wchar_t* PlatformIdChrome = L"chrome";
inline const wchar_t* PlatformIdFirefox = L"firefox";
inline const wchar_t* PlatformIdSafari = L"safari";
inline const wchar_t* PlatformIdEdge = L"edge";

// Mobile platforms
inline const wchar_t* PlatformIdAndroid = L"android";
inline const wchar_t* PlatformIdIOS = L"ios";

} // namespace answered