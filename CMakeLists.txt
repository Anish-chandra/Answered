cmake_minimum_required(VERSION 3.21)
project(Answered VERSION 1.0.0 LANGUAGES CXX)

# C++ standard
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Dear ImGui - use source files directly (no CMakeLists.txt in upstream ImGui)
set(CMAKE_IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
set(IMGUI_DIR "${CMAKE_IMGUI_DIR}")

# nlohmann/json - single header location
set(NLOHMANN_JSON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann_json/single_include")

# WebView2 SDK - bundled native header/lib directory
set(WEBVIEW2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/WebView2/build/native")

# Dear ImGui static library (upstream ImGui has no CMakeLists.txt)
add_library(imgui STATIC
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
    ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
)
target_include_directories(imgui PUBLIC
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
)
target_link_libraries(imgui PUBLIC d3d11 dxgi)

# Target setup - list all source files
add_executable(Answered WIN32
    # Entry point
    src/main.cpp

    # Precompiled header
    src/pch.cpp
    
    # Core modules
    src/core/Application.cpp
    src/core/MainWindow.cpp
    src/core/Logger.cpp
    src/core/ConfigManager.cpp
    src/core/EventManager.cpp
    src/core/TrayIcon.cpp
    src/core/HotkeyManager.cpp
    src/core/AiProfile.cpp
    src/core/AiProfileManager.cpp
    src/core/ConversationManager.cpp
    src/core/ConversationExporter.cpp
    src/core/ContextBuilder.cpp
    src/core/AttachmentSet.cpp
    src/core/DocumentExtractor.cpp
    src/core/AiSettingsResolver.cpp
    src/core/BackgroundWindowResolver.cpp
    src/core/ScreenCapture.cpp
    src/core/ScreenInspection.cpp
    
    # Renderer
    src/renderer/Renderer.cpp
    src/renderer/D3D11Renderer.cpp
    src/renderer/ImGuiManager.cpp
    
    # UI modules
    src/ui/Dashboard.cpp
    src/ui/PlatformRegistry.cpp
    src/ui/CompatibilityScanner.cpp
    src/ui/SystemInfo.cpp
    src/ui/ProcessExplorerUI.cpp
    src/ui/WindowExplorerUI.cpp
    src/ui/DeviceMonitorUI.cpp
    src/ui/NetworkMonitorUI.cpp
    src/ui/BrowserUI.cpp
    src/ui/Authentication.cpp
    src/ui/Settings.cpp
    src/ui/Logs.cpp
    src/ui/About.cpp
    src/ui/AppShell.cpp
    src/ui/AssistantUI.cpp
    src/ui/CaptureOverlay.cpp
    src/ui/MarkdownRenderer.cpp

    # AI engine foundation
    src/ai/AiEngine.cpp
    src/ai/AiHttp.cpp
    src/ai/AiProviderRegistry.cpp
    src/ai/AiProvider.cpp
    src/ai/AiCredentials.cpp
    src/ai/SystemPromptBuilder.cpp
    src/ai/providers/OpenAiProvider.cpp
    src/ai/providers/GroqProvider.cpp
    src/ai/providers/DeepSeekProvider.cpp
    src/ai/providers/ZaiProvider.cpp
    src/ai/providers/OllamaProvider.cpp
    src/ai/providers/AnthropicProvider.cpp
    src/ai/providers/GeminiProvider.cpp
    
    # Windows diagnostic modules
    src/windows/SystemInfo.cpp
    src/windows/ProcessExplorer.cpp
    src/windows/WindowExplorer.cpp
    src/windows/DeviceMonitor.cpp
    src/windows/MicrophoneManager.cpp
    src/windows/NetworkManager.cpp
    src/windows/CaptureManager.cpp
    
    # Interview Mode
    src/interview/TranscriptManager.cpp
    src/interview/QuestionDetector.cpp
    src/interview/InterviewContext.cpp
    src/interview/PcmConverter.cpp
    src/audio/WasapiAudioCapture.cpp
    src/audio/UtteranceSegmenter.cpp
    src/audio/WavWriter.cpp
    src/audio/WhisperTranscriber.cpp
    src/audio/AudioSession.cpp
    src/audio/AudioTab.cpp
    src/interview/MoonshineProvider.cpp
    src/interview/InterviewEngine.cpp
    src/interview/InterviewUI.cpp

    # Browser
    src/browser/WebViewManager.cpp
    
    # Auth modules
    src/auth/SupabaseClient.cpp
    src/auth/OAuthManager.cpp
    src/auth/SecureStorage.cpp
    
    # Platform modules
    src/platforms/PlatformDatabase.cpp
    src/platforms/CompatibilityEngine.cpp
    
    # Storage modules
    src/storage/JsonManager.cpp
    src/storage/HistoryManager.cpp
)

# Target links - use actual Windows libraries
target_link_libraries(Answered
    PRIVATE
    imgui
    d3d11
    dxgi
    shell32
    ole32
    winhttp
    ${WEBVIEW2_DIR}/x64/WebView2LoaderStatic.lib
)

# Include directories
target_include_directories(Answered
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
    ${NLOHMANN_JSON_DIR}
    ${WEBVIEW2_DIR}/include
)

# Compile definitions
target_compile_definitions(Answered
    PRIVATE
    _WINDOWS
    WIN32
    _HAS_WARNINGS=0
    NOMINMAX
    CRT_SECURE_NO_WARNINGS
)

# Set output name and path
set_target_properties(Answered
    PROPERTIES
    WINDOWS_INSTALLER "nsis"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/Release"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/Debug"
    DEBUG_POSTFIX "d"
)

# Ship the local Moonshine worker next to the executable so Interview Mode can
# find it at runtime.
add_custom_command(TARGET Answered POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Answered>/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/moonshine_worker.py"
        "$<TARGET_FILE_DIR:Answered>/tools/moonshine_worker.py"
    COMMENT "Copying Moonshine worker script")

# CPack setup
set(CPACK_PROJECT_NAME Answered)
set(CPACK_PROJECT_VERSION ${PROJECT_VERSION})
set(CPACK_INSTALL_CMAKE_PROJECTS true)
include(CPack)

# Automated AI engine tests (console executable; no API keys or network
# access to real providers required - a local test server is used).
enable_testing()
add_executable(AiEngineTests
    tests/AiEngineTests.cpp
    src/ai/AiEngine.cpp
    src/ai/AiHttp.cpp
    src/ai/AiProviderRegistry.cpp
    src/ai/AiCredentials.cpp
    src/ai/SystemPromptBuilder.cpp
    src/ai/providers/OpenAiProvider.cpp
    src/ai/providers/GroqProvider.cpp
    src/ai/providers/DeepSeekProvider.cpp
    src/ai/providers/ZaiProvider.cpp
    src/ai/providers/OllamaProvider.cpp
    src/ai/providers/AnthropicProvider.cpp
    src/ai/providers/GeminiProvider.cpp
    src/core/Logger.cpp
    src/core/AiProfile.cpp
    src/core/AiProfileManager.cpp
    src/core/ConfigManager.cpp
    src/core/ConversationManager.cpp
    src/core/ConversationExporter.cpp
    src/core/ContextBuilder.cpp
    src/core/AiSettingsResolver.cpp
    src/core/AttachmentSet.cpp
    src/core/DocumentExtractor.cpp
    src/core/BackgroundWindowResolver.cpp
    src/core/ScreenCapture.cpp
    src/core/ScreenInspection.cpp
    src/interview/TranscriptManager.cpp
    src/interview/QuestionDetector.cpp
    src/interview/InterviewContext.cpp
    src/interview/PcmConverter.cpp
    src/audio/WasapiAudioCapture.cpp
    src/audio/UtteranceSegmenter.cpp
    src/audio/WavWriter.cpp
    src/audio/WhisperTranscriber.cpp
    src/interview/MoonshineProvider.cpp
    src/auth/SecureStorage.cpp
)
target_link_libraries(AiEngineTests
    PRIVATE
    imgui
    winhttp
    ws2_32
    crypt32
    advapi32
    ole32
    oleaut32
    shell32
    windowscodecs
    dwmapi
    uiautomationcore
    gdi32
    user32
)
target_compile_definitions(AiEngineTests
    PRIVATE
    NOMINMAX
    CRT_SECURE_NO_WARNINGS
)
target_include_directories(AiEngineTests
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
    ${NLOHMANN_JSON_DIR}
)
add_test(NAME AiEngineTests COMMAND AiEngineTests)