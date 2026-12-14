#pragma once

#include <string>
#include <vector>
#include <map>
#include <nlohmann/json.hpp>

namespace answered {

// Application configuration structures

struct PlatformEntry {
    std::wstring id;
    std::wstring name;
    std::wstring category;
    std::wstring website;
    std::wstring supportedOS;
    std::wstring browserRequirements;
    std::wstring hardwareRequirements;
    std::wstring cameraRequirements;
    std::wstring microphoneRequirements;
    std::wstring screenRequirements;
    std::wstring documentation;
    std::wstring knownIssues;
    std::wstring verificationStatus;
    std::wstring lastVerification;
};

struct CompatibilityResult {
    std::wstring platformId;
    std::wstring platformName;
    bool pass;
    bool fail;
    bool unknown;
    std::wstring diagnostics;
};

struct DiagnosticReport {
    std::wstring platformId;
    std::wstring windowsVersion;
    std::wstring cpuArchitecture;
    int ramGB;
    std::wstring gpuName;
    bool gpuSupport;
    std::vector<CompatibilityResult> results;
};

// Configuration constants
inline constexpr int MAX_PLATFORMS = 134;
inline constexpr int MAX_COMPATIBILITY_CHECKS = 10;

// Color scheme for the dark theme
struct ColorScheme {
    std::array<float, 4> background{0.1f, 0.1f, 0.1f, 1.0f};       // Dark main background
    std::array<float, 4> sidebar{0.12f, 0.12f, 0.14f, 1.0f};       // Sidebar background
    std::array<float, 4> card{0.15f, 0.15f, 0.18f, 1.0f};           // Card background
    std::array<float, 4> text{1.0f, 1.0f, 1.0f, 1.0f};              // Primary text
    std::array<float, 4> mutedText{0.6f, 0.6f, 0.6f, 1.0f};          // Muted text
    std::array<float, 4> accent{0.0f, 0.8f, 0.6f, 1.0f};            // Accent (mint/cyan)
    std::array<float, 4> accentHover{0.0f, 0.7f, 0.5f, 1.0f};        // Accent hover
    std::array<float, 4> error{1.0f, 0.3f, 0.3f, 1.0f};             // Error red
    std::array<float, 4> warning{1.0f, 0.8f, 0.2f, 1.0f};           // Warning yellow
    std::array<float, 4> success{0.2f, 0.8f, 0.4f, 1.0f};            // Success green
};

// Menu IDs
enum class MenuId {
    Dashboard = 1,
    PlatformRegistry,
    CompatibilityScanner,
    SystemDiagnostics,
    ProcessExplorer,
    WindowExplorer,
    DeviceMonitor,
    NetworkMonitor,
    Browser,
    Authentication,
    Settings,
    Logs,
    About
};

// Message constants
inline constexpr wchar_t* MSG_WINDOW_CREATED = L"Main window created";
inline constexpr wchar_t* MSG_RENDERER_INIT = L"Renderer initialized";
inline constexpr wchar_t* MSG_IMGUI_INIT = L"ImGui initialized";
inline constexpr wchar_t* MSG_CONFIG_LOADED = L"Configuration loaded";
inline constexpr wchar_t* MSG_ERROR = L"Error";
inline constexpr wchar_t* MSG_INFO = L"Info";

// Platform categories
inline constexpr wchar_t* CategoryDesktop = L"desktop";
inline constexpr wchar_t* CategoryMobile = L"mobile";
inline constexpr wchar_t* CategoryConsole = L"console";
inline constexpr wchar_t* CategoryBrowser = L"browser";
inline constexpr wchar_t* CategoryFramework = L"framework";

} // namespace answered