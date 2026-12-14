#include "pch.h"
#include "ui/AssistantUI.h"
#include "ui/CaptureOverlay.h"

#include <commdlg.h>
#include <d3d11.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <cwchar>
#include <future>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/AiProfileManager.h"
#include "core/ConfigManager.h"
#include "core/ConversationExporter.h"
#include "core/AttachmentSet.h"
#include "core/DocumentExtractor.h"
#include "core/ConversationManager.h"
#include "core/Utf8.h"

#include "ai/AiCredentials.h"
#include "ai/AiEngine.h"
#include "ai/AiProvider.h"
#include "ai/ConnectionTest.h"
#include "ai/ImagePayload.h"
#include "ai/SystemPromptBuilder.h"
#include "ai/providers/OllamaProvider.h"
#include "core/AiSettingsResolver.h"
#include "core/ContextBuilder.h"
#include "core/ContextBudget.h"

#include "ui/CaptureGeometry.h"
#include "ui/MarkdownRenderer.h"
#include "ui/Theme.h"
#include "core/SafeWin32.h"
#include "interview/InterviewUI.h"
#include "audio/AudioTab.h"

#pragma comment(lib, "comdlg32.lib")

namespace answered {

// Global capture overlay instance — defined in CaptureOverlay.cpp.
extern CaptureOverlay g_captureOverlay;

// — end extern declaration

namespace {

// Maximum number of previous messages sent to the provider. Bounds the
// request size for very long conversations.
constexpr size_t kMaxRequestMessages = 40;
constexpr float kMinSidebarWidth = 120.0f;
constexpr float kMaxSidebarWidth = 320.0f;

// Context budget for the ContextBuilder.
// Uses conservative defaults: 8192 input tokens, 4096 output reserve.
constexpr size_t kDefaultMaxInputTokens = 8192;
constexpr size_t kDefaultMaxOutputTokens = 4096;

double nowSeconds()
{
    return std::chrono::duration<double>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// Standard ImGui resize callback for a std::string-backed input.
int InputTextResizeCallback(ImGuiInputTextCallbackData* data)
{
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* value = static_cast<std::string*>(data->UserData);
        value->resize(static_cast<size_t>(data->BufTextLen));
        data->Buf = value->data();
    }
    return 0;
}

// Truncates UTF-8 text to fit maxWidth pixels, appending "...".
std::string ellipsize(const std::string& text, float maxWidth)
{
    if (maxWidth <= 0.0f || ImGui::CalcTextSize(text.c_str()).x <= maxWidth) {
        return text;
    }
    const char* ellipsis = "...";
    const float ellipsisWidth = ImGui::CalcTextSize(ellipsis).x;
    std::string result = text;
    while (!result.empty()) {
        size_t cut = result.size() - 1;
        while (cut > 0 &&
               (static_cast<unsigned char>(result[cut]) & 0x80) == 0x80) {
            --cut;
        }
        result.resize(cut);
        if (ImGui::CalcTextSize((result + ellipsis).c_str()).x <= maxWidth) {
            break;
        }
    }
    return result + ellipsis;
}

// Animated indicator shown while an answer streams in.
void streamingIndicator()
{
    const int dots = 1 + static_cast<int>(ImGui::GetTime() * 2.0) % 3;
    ImGui::TextDisabled("generating%s", std::string(static_cast<size_t>(dots), '.').c_str());
}

// Native Save dialog for conversation export. Returns "" when cancelled.
std::string saveFileDialog(HWND owner, const std::string& defaultName)
{
    wchar_t fileBuffer[MAX_PATH * 2] = L"";
    const std::wstring wideName = answered::from_utf8(defaultName);
    if (!wideName.empty()) {
        wcsncpy_s(fileBuffer, wideName.c_str(), _TRUNCATE);
    }

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Markdown (*.md)\0*.md\0Text (*.txt)\0*.txt\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuffer;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuffer));
    ofn.lpstrDefExt = L"md";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetSaveFileNameW(&ofn)) {
        return {};
    }
    return answered::to_utf8(fileBuffer);
}

// Native Open dialog for attachments. Returns "" when cancelled.
std::string openFileDialog(HWND owner)
{
    wchar_t fileBuffer[MAX_PATH * 2] = L"";

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter =
        L"Supported files (*.txt;*.md;*.csv;*.json;*.pdf;*.docx;*.png;*.jpg;*.jpeg;*.bmp;*.webp)\0"
        L"*.txt;*.md;*.csv;*.json;*.pdf;*.docx;*.png;*.jpg;*.jpeg;*.bmp;*.webp\0"
        L"All files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuffer;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuffer));
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetOpenFileNameW(&ofn)) {
        return {};
    }
    return answered::to_utf8(fileBuffer);
}

} // namespace

// ============================================================================
// Lifecycle and wiring
// ============================================================================

AssistantUI::AssistantUI()
{
    // Capacities are required by the resize-callback input pattern.
    m_input.reserve(1024);
    m_search.reserve(256);
    m_keyInput.reserve(256);
    m_customModelBuffer.reserve(256);
    m_renameBuffer.reserve(256);

    // Reused for Markdown fenced-code copy buttons. Capturing `this` is safe:
    // the handler is a member and never outlives the object.
    m_markdownCopyHandler = [this](const std::string& text) {
        copyToClipboard(text);
        showToast("Code copied");
    };
}

AssistantUI::~AssistantUI()
{
    // A pending export is a short file write; wait so the future never
    // outlives the object.
    if (m_exportFuture.valid()) {
        m_exportFuture.wait();
    }
    if (m_connectionFuture.valid()) {
        m_connectionFuture.wait();
    }
    // WebView2 must be torn down before the ImGui context/window it lives in.
    m_browser.shutdown();
    releasePreviewTexture();
}

void AssistantUI::setOpenDashboardCallback(std::function<void()> callback)
{
    m_openDashboard = std::move(callback);
}

void AssistantUI::setD3DDevice(ID3D11Device* device, ID3D11DeviceContext* context)
{
    m_d3dDevice = device;
    m_d3dContext = context;
}

void AssistantUI::setImGuiContext(ImGuiContext* context)
{
    m_imGuiContext = context;
}

void AssistantUI::setEngine(ai::AiEngine* engine)
{
    m_engine = engine;
}

void AssistantUI::setOllamaProvider(ai::OllamaProvider* provider)
{
    m_ollama = provider;
}

void AssistantUI::setProfileManager(AiProfileManager* profiles)
{
    m_profiles = profiles;
}

void AssistantUI::setConversationManager(ConversationManager* conversations)
{
    m_conversations = conversations;
    refreshActiveConversation();
}

void AssistantUI::onFileDropped(const char* path, int x, int y)
{
    (void)x;
    (void)y;
    if (path != nullptr && path[0] != '\0') {
        addAttachment(path);
    }
}

// ============================================================================
// Rendering entry point
// ============================================================================

void AssistantUI::render(HWND hwnd)
{
    m_hwnd = hwnd;

    // Never issue ImGui calls without the matching context. A synchronous
    // message dispatch (file dialog, foreground switch, cross-process call)
    // must not be able to redirect this frame into another window's context.
    if (ImGui::GetCurrentContext() == nullptr) {
        return;
    }
    if (m_imGuiContext != nullptr && ImGui::GetCurrentContext() != m_imGuiContext) {
        return;
    }

    // Drain engine events on the UI thread before drawing the new state.
    pollEngineEvents();

    // Deliver finished background capture/inspection results.
    pollCaptureJobs();

    // Interview sessions keep running (audio polling, question detection)
    // even when another section is displayed.
    if (m_interviewUI) {
        m_interviewUI->update();
    }
    // Audio capture/transcription also keeps running across tabs.
    if (m_audioTab) {
        m_audioTab->update();
    }

    // Deliver the result of a background Markdown export.
    if (m_exportFuture.valid() &&
        m_exportFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const ExportResult result = m_exportFuture.get();
        if (result.ok) {
            showToast("Exported to " + result.path);
        } else {
            m_errorText = "Export failed: " + result.error;
            setState(UiState::Error);
        }
    }

    // Detect an externally changed active conversation without copying the
    // conversation every frame.
    if (m_conversations) {
        const std::string active = m_conversations->activeConversationId();
        if (active != m_activeConversationId) {
            refreshActiveConversation();
        }
    }

    // Phase 9E-Fix (F4): invalidate the context preview whenever any input
    // that affects request construction changes. The fingerprint is cheap;
    // the preview itself is only rebuilt when the window is open.
    if (contextFingerprint() != m_contextFingerprint) {
        m_contextPreviewStale = true;
    }

    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));
    const bool open = ImGui::Begin(
        "##AnsweredAssistantRoot", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PopStyleVar();
    if (!open) {
        ImGui::End();
        return;
    }

    renderHeader();
    renderSectionNav();
    ImGui::Separator();
    if (static_cast<int>(m_activeSection) != m_lastRenderedSection) {
        m_lastRenderedSection = static_cast<int>(m_activeSection);
        Logger::get().info("Assistant: rendering section " +
                           std::to_string(m_lastRenderedSection));
    }
    switch (m_activeSection) {
    case Section::Ask:
        renderAskTab();
        break;
    case Section::Browser:
        renderBrowserSection();
        break;
    case Section::Interview:
        if (!m_interviewUI) {
            m_interviewUI = std::make_unique<interview::InterviewUI>();
            m_interviewUI->initialize(
                m_engine, m_conversations, m_profiles,
                answered::to_utf8(ConfigManager::get().getAppDir()), m_hwnd);
        }
        m_interviewUI->render();
        break;
    case Section::Audio: {
        audio::AudioTab* tab = ensureAudioTab();
        if (tab != nullptr) {
            tab->render();
        }
        break;
    }
    }

    // Toast overlay (bottom of the assistant window).
    if (!m_toast.empty()) {
        if (nowSeconds() < m_toastUntil) {
            ImGui::SetCursorPosY(ImGui::GetWindowHeight() - 32.0f);
            ImGui::TextColored(ui::accentText(), "%s", m_toast.c_str());
        } else {
            m_toast.clear();
        }
    }

    renderClearPopup();
    renderDeletePopup();
    ImGui::End();

    // Region capture overlay (owns its own Begin/End).
    if (m_captureOverlayActive) {
        g_captureOverlay.render();
        if (!g_captureOverlay.isRunning()) {
            if (g_captureOverlay.hasImage()) {
                if (m_captureFlow.flow() == CaptureFlow::Selecting) {
                    m_captureFlow.selectRegion(g_captureOverlay.imageWidth(),
                                               g_captureOverlay.imageHeight());
                }
                m_pendingCapture = PendingCapture{};
                m_pendingCapture.kind = PendingKind::Image;
                m_pendingCapture.bgra = g_captureOverlay.imagePixels();
                m_pendingCapture.png = g_captureOverlay.imagePng();
                m_pendingCapture.width = g_captureOverlay.imageWidth();
                m_pendingCapture.height = g_captureOverlay.imageHeight();
                m_pendingCapture.sourceApplication = "Desktop";
                m_pendingCapture.sourceTitle = "Screen region";
                m_pendingCapture.sourceIsRegion = true;
            } else if (!g_captureOverlay.lastError().empty()) {
                m_errorText = g_captureOverlay.lastError();
                setState(UiState::Error);
                m_captureFlow.cancel();
            }
            g_captureOverlay.reset();
            m_captureOverlayActive = false;
        }
    }

    // Preview of a pending capture/inspection (own Begin/End).
    renderPendingPreview();

    // The context preview is a separate window with its own begin/end.
    renderContextPreview();

    // The native WebView2 child must be hidden whenever an ImGui surface
    // (popup, preview, overlay) could overlap it.
    updateBrowserHost();
}

// ============================================================================
// Section navigation and Browser host
// ============================================================================

void AssistantUI::setActiveSection(Section section)
{
    if (m_activeSection == section) {
        return;
    }
    m_activeSection = section;
    m_sectionSelectionRequested = true;
    Logger::get().info("Assistant: section requested " +
                       std::to_string(static_cast<int>(section)));
    if (section != Section::Browser && m_browserInitialized) {
        m_browser.setVisible(false);
        m_browserHostVisible = false;
    }
}

void AssistantUI::renderSectionNav()
{
    const bool forceSelection = m_sectionSelectionRequested;
    // Snapshot before any tab item mutates m_activeSection in this frame.
    const Section requested = m_activeSection;
    m_sectionSelectionRequested = false;

    if (ImGui::BeginTabBar("##AssistantSections",
                           ImGuiTabBarFlags_FittingPolicyScroll)) {
        const auto itemFlags = [forceSelection, requested](Section section) {
            return (forceSelection && requested == section)
                ? ImGuiTabItemFlags_SetSelected : 0;
        };
        if (ImGui::BeginTabItem("Chat", nullptr, itemFlags(Section::Ask))) {
            m_activeSection = Section::Ask;
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Browser", nullptr, itemFlags(Section::Browser))) {
            m_activeSection = Section::Browser;
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Interview Mode", nullptr,
                                itemFlags(Section::Interview))) {
            m_activeSection = Section::Interview;
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Audio", nullptr, itemFlags(Section::Audio))) {
            m_activeSection = Section::Audio;
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void AssistantUI::ensureBrowserInitialized()
{
    if (m_browserInitialized || !win32::isValidWindow(m_hwnd)) {
        return;
    }
    m_browserInitialized = true;
    m_browser.setUserDataFolderSuffix(L"\\Assistant");
    if (!m_browser.initialize(m_hwnd)) {
        m_browserError = answered::to_utf8(m_browser.getLastError());
        if (m_browserError.empty()) {
            m_browserError = "WebView2 could not be initialized.";
        }
    }
}

void AssistantUI::retryBrowserInitialization()
{
    // A failed environment/controller can be retried explicitly; the old
    // controller and COM objects are released first.
    m_browser.shutdown();
    m_browserInitialized = false;
    m_browserError.clear();
    m_pendingNavigation.clear();
    ensureBrowserInitialized();
}

void AssistantUI::renderBrowserSection()
{
    ensureBrowserInitialized();

    const bool ready = m_browser.isInitialized();

    // Deliver a navigation queued while the controller was still starting.
    if (ready && !m_pendingNavigation.empty()) {
        m_browserError.clear();
        if (!m_browser.navigate(m_pendingNavigation)) {
            m_browserError = answered::to_utf8(m_browser.getLastError());
        }
        m_pendingNavigation.clear();
    }

    ImGui::BeginDisabled(!m_browser.canGoBack());
    if (ImGui::SmallButton("<")) {
        m_browser.goBack();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_browser.canGoForward());
    if (ImGui::SmallButton(">")) {
        m_browser.goForward();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::SmallButton("Reload")) {
        m_browser.reload();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_browser.isLoading());
    if (ImGui::SmallButton("Stop")) {
        m_browser.stop();
    }
    ImGui::EndDisabled();

    ImGui::SetNextItemWidth(-100.0f);
    const bool submitted = ImGui::InputTextWithHint(
        "##browserAddress", "https://example.com",
        m_browserAddress, sizeof(m_browserAddress),
        ImGuiInputTextFlags_EnterReturnsTrue);
    const bool hasAddress = m_browserAddress[0] != '\0';
    ImGui::SameLine();
    ImGui::BeginDisabled(!hasAddress);
    const bool goClicked = ImGui::Button("Go", ImVec2(80.0f, 0.0f));
    ImGui::EndDisabled();
    if (hasAddress && (goClicked || submitted)) {
        m_browserError.clear();
        const std::wstring url = answered::from_utf8(m_browserAddress);
        if (ready) {
            if (!m_browser.navigate(url)) {
                m_browserError = answered::to_utf8(m_browser.getLastError());
            }
        } else if (m_browser.getState() != WebViewManager::State::Failed) {
            // Queue instead of failing with "not ready yet".
            m_pendingNavigation = url;
            showToast("The browser is starting; the address opens when it is ready.");
        } else {
            m_browserError = "The browser is not available. " +
                answered::to_utf8(m_browser.getLastError());
        }
    }

    // Status line (never shows credentials; URL only).
    switch (m_browser.getState()) {
    case WebViewManager::State::Ready: {
        ImGui::TextColored(ui::readyText(), "%s",
                           m_browser.isLoading() ? "Loading..." : "Ready");
        if (!m_browser.getRuntimeVersion().empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("| WebView2 %s",
                answered::to_utf8(m_browser.getRuntimeVersion()).c_str());
        }
        break;
    }
    case WebViewManager::State::Initializing:
        ImGui::TextDisabled("Starting WebView2...");
        break;
    case WebViewManager::State::Failed: {
        ImGui::TextColored(ui::errorText(), "Browser initialization failed.");
        const std::string detail = answered::to_utf8(m_browser.getLastError());
        if (!detail.empty()) {
            ImGui::TextWrapped("%s", detail.c_str());
        }
        if (ImGui::SmallButton("Retry")) {
            retryBrowserInitialization();
        }
        break;
    }
    default:
        ImGui::TextDisabled("WebView2 not initialized.");
        break;
    }
    if (!m_browserError.empty()) {
        ImGui::TextColored(ui::errorText(), "%s", m_browserError.c_str());
    }

    // Reserve the rest of the window for the native WebView2 child. Convert
    // the ImGui screen position to Assistant client coordinates.
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    POINT client{ static_cast<LONG>(origin.x), static_cast<LONG>(origin.y) };
    if (win32::isValidWindow(m_hwnd) && ::ScreenToClient(m_hwnd, &client)) {
        m_browserBounds.left = client.x;
        m_browserBounds.top = client.y;
        m_browserBounds.right = client.x + static_cast<LONG>(available.x);
        m_browserBounds.bottom = client.y + static_cast<LONG>(available.y);
        m_browserBoundsValid = available.x > 1.0f && available.y > 1.0f;
    } else {
        m_browserBoundsValid = false;
    }
    ImGui::Dummy(ImVec2(std::max(1.0f, available.x), std::max(1.0f, available.y)));
}

void AssistantUI::updateBrowserHost()
{
    if (!m_browserInitialized) {
        return;
    }
    // Hide the native child whenever any ImGui popup or the capture overlay
    // could appear above it (the WebView2 HWND is always z-above ImGui).
    const bool popupOpen = ImGui::IsPopupOpen(
        nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    const bool previewOpen = m_pendingCapture.kind != PendingKind::None;
    const bool shouldShow = m_activeSection == Section::Browser &&
        m_browserBoundsValid && !popupOpen && !previewOpen &&
        !m_captureOverlayActive && !m_openContextPreview;

    if (shouldShow) {
        m_browser.setBounds(static_cast<int>(m_browserBounds.left),
                            static_cast<int>(m_browserBounds.top),
                            static_cast<int>(m_browserBounds.right - m_browserBounds.left),
                            static_cast<int>(m_browserBounds.bottom - m_browserBounds.top));
        m_browser.setVisible(true);
        m_browserHostVisible = true;
    } else if (m_browserHostVisible || m_activeSection != Section::Browser) {
        m_browser.setVisible(false);
        m_browserHostVisible = false;
    }
}

// ============================================================================
// Hotkey entry points
// ============================================================================

void AssistantUI::triggerSnipFromHotkey()
{
    setActiveSection(Section::Ask);
    openWindowPicker(false);
}

void AssistantUI::triggerInspectFromHotkey()
{
    setActiveSection(Section::Ask);
    openWindowPicker(true);
}

void AssistantUI::startNewConversation()
{
    createConversation();
}

void AssistantUI::requestStopGeneration()
{
    if (m_engine != nullptr && m_engine->isBusy() && m_requestId != 0) {
        cancelRequest();
    }
}

void AssistantUI::toggleInterviewSession()
{
    if (m_interviewUI) {
        m_interviewUI->toggleSession();
    }
}

void AssistantUI::answerLastQuestion()
{
    if (m_interviewUI) {
        m_interviewUI->answerLastQuestion();
    }
}

void AssistantUI::toggleAudioListening()
{
    setActiveSection(Section::Audio);
    audio::AudioTab* tab = ensureAudioTab();
    if (tab != nullptr) {
        tab->toggleListening();
    }
}

audio::AudioTab* AssistantUI::ensureAudioTab()
{
    if (!m_audioTab) {
        m_audioTab = std::make_unique<audio::AudioTab>();
        m_audioTab->initialize(
            m_engine,
            m_engine != nullptr ? &m_engine->credentials() : nullptr,
            m_conversations, m_profiles);
        m_audioTab->setOpenSettingsCallback([this]() {
            m_openAiConfigPopup = true;
        });
    }
    return m_audioTab.get();
}

// ============================================================================
// Header, window menu and provider line
// ============================================================================

void AssistantUI::renderHeader()
{
    const ImGuiStyle& style = ImGui::GetStyle();

    // Reserve the right side for the four compact actions.
    const float actionsWidth =
        ImGui::CalcTextSize("Dashboard").x + ImGui::CalcTextSize("+ New").x +
        ImGui::CalcTextSize("Clear").x + ImGui::CalcTextSize("Configure").x +
        style.FramePadding.x * 8.0f + style.ItemSpacing.x * 3.0f;
    const float windowWidth = ImGui::GetWindowWidth();
    const float actionsStart = windowWidth - style.WindowPadding.x - actionsWidth;
    // On a narrow window the actions move to a second row instead of being
    // clipped.
    const bool compact = actionsStart <
        ImGui::CalcTextSize("Answered").x + 150.0f;

    ImGui::PushStyleColor(ImGuiCol_Text, ui::accentText());
    ImGui::TextUnformatted("Answered");
    ImGui::PopStyleColor();

    // Active model and profile, truncated instead of clipped when narrow.
    std::string label = configuredProviderId();
    const std::string model = configuredModelId();
    if (!model.empty()) {
        label += label.empty() ? model : " / " + model;
    }
    const std::string profile = activeProfileName();
    if (!profile.empty()) {
        label += label.empty() ? profile : " / " + profile;
    }
    if (!label.empty()) {
        const float labelsMax = compact
            ? ImGui::GetContentRegionAvail().x - 16.0f
            : actionsStart - ImGui::GetCursorPosX() - 16.0f;
        if (labelsMax > 24.0f) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", ellipsize(label, labelsMax).c_str());
        }
    }

    // Right-aligned compact actions (same row when there is room).
    if (!compact) {
        ImGui::SameLine();
    }
    if (ImGui::GetCursorPosX() < actionsStart) {
        ImGui::SetCursorPosX(actionsStart);
    }
    if (ImGui::SmallButton("Dashboard")) {
        if (m_openDashboard) {
            m_openDashboard();
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("+ New")) {
        createConversation();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) {
        m_openClearPopup = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Configure")) {
        m_openAiConfigPopup = true;
    }
    if (m_openAiConfigPopup) {
        ImGui::OpenPopup("##AiConfiguration");
        m_openAiConfigPopup = false;
    }
    renderAiConfigPopup();
}

void AssistantUI::renderWindowMenu()
{
    if (!ImGui::BeginPopup("##AssistantWindowMenu")) {
        return;
    }
    ImGui::SeparatorText("Assistant window");
    if (ImGui::MenuItem("Minimize")) {
        if (win32::isValidWindow(m_hwnd)) {
            ::ShowWindow(m_hwnd, SW_MINIMIZE);
        }
    }
    if (ImGui::MenuItem("Hide to tray")) {
        if (win32::isValidWindow(m_hwnd)) {
            ::ShowWindow(m_hwnd, SW_HIDE);
        }
    }
    if (ImGui::MenuItem("Show conversation list", nullptr, m_showSidebar)) {
        m_showSidebar = !m_showSidebar;
    }
    ImGui::Separator();
    if (ImGui::MenuItem("AI configuration...")) {
        m_openAiConfigPopup = true;
    }
    if (ImGui::MenuItem("Copy conversation")) {
        copyConversation();
    }
    if (ImGui::MenuItem("Export conversation...")) {
        exportActiveConversation();
    }
    ImGui::Separator();
    ImGui::BeginDisabled(!m_hasLastRequest || (m_engine != nullptr && m_engine->isBusy()));
    if (ImGui::MenuItem("Regenerate last answer")) {
        regenerateLast();
    }
    if (ImGui::MenuItem("Continue last answer")) {
        continueLast();
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!m_hasLastRequest || m_state != UiState::Error);
    if (ImGui::MenuItem("Retry failed request")) {
        retryLast();
    }
    ImGui::EndDisabled();
    ImGui::Separator();
    if (ImGui::MenuItem("Clear conversation")) {
        m_openClearPopup = true;
    }
    ImGui::Separator();
    ImGui::TextDisabled("Show / hide with Ctrl+Alt+A.");
    ImGui::TextDisabled("Position and size are restored automatically.");
    ImGui::EndPopup();
}

// ============================================================================
// AI configuration popup
// ============================================================================

void AssistantUI::renderAiConfigPopup()
{
    if (!ImGui::BeginPopup("##AiConfiguration")) {
        return;
    }
    ImGui::SeparatorText("AI configuration");
    if (!m_engine) {
        ImGui::TextDisabled("AI engine not connected.");
        ImGui::EndPopup();
        return;
    }

    ImGui::PushItemWidth(320.0f);
    const std::string providerId = configuredProviderId();
    const std::string modelId = configuredModelId();

    // Provider
    ImGui::TextUnformatted("Provider");
    if (ImGui::BeginCombo("##provider", providerId.empty() ? "No provider" : providerId.c_str())) {
        for (const ai::Provider* provider : m_engine->registry().all()) {
            const bool selected = (providerId == provider->id());
            if (ImGui::Selectable(provider->id(), selected)) {
                saveProviderSelection(provider->id());
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }

    // Model
    ImGui::TextUnformatted("Model");
    if (ImGui::BeginCombo("##model", modelId.empty() ? "Default model" : modelId.c_str())) {
        const ai::Provider* provider = m_engine->registry().find(providerId);
        if (provider != nullptr) {
            for (const std::string& known : provider->knownModels()) {
                const bool selected = (modelId == known);
                if (ImGui::Selectable(known.c_str(), selected)) {
                    saveModelSelection(known);
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
        }
        ImGui::Separator();
        if (ImGui::Selectable("Custom model id...")) {
            m_customModelMode = true;
            m_customModelBuffer = modelId;
            m_customModelBuffer.reserve(m_customModelBuffer.size() + 16);
        }
        ImGui::EndCombo();
    }
    if (m_customModelMode) {
        ImGui::SetNextItemWidth(210.0f);
        const bool entered = ImGui::InputText(
            "##customModel", m_customModelBuffer.data(),
            m_customModelBuffer.capacity() + 1,
            ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_EnterReturnsTrue,
            InputTextResizeCallback, &m_customModelBuffer);
        ImGui::SameLine();
        if (ImGui::Button("Use", ImVec2(50.0f, 0.0f)) || entered) {
            saveModelSelection(answered::trimAiProfileText(m_customModelBuffer));
            if (m_configError.empty()) {
                m_customModelMode = false;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(60.0f, 0.0f))) {
            m_customModelMode = false;
        }
    }

    // Profile
    ImGui::TextUnformatted("Profile");
    const std::string profileName = activeProfileName();
    if (ImGui::BeginCombo("##profile", profileName.empty() ? "Default profile" : profileName.c_str())) {
        if (!m_profiles) {
            ImGui::TextDisabled("Profiles unavailable");
        } else {
            const std::string activeId = m_profiles->activeProfileId();
            for (const AiProfile& profile : m_profiles->profiles()) {
                const bool selected = (profile.id == activeId);
                if (ImGui::Selectable((profile.name + "##" + profile.id).c_str(), selected)) {
                    saveProfileSelection(profile.id);
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
        }
        ImGui::EndCombo();
    }

    // API key
    ImGui::SeparatorText("API key");
    const bool requiresKey = providerRequiresApiKey(providerId);
    const bool hasKey = providerHasApiKey(providerId);
    if (!requiresKey) {
        ImGui::TextDisabled("Local provider - no API key required.");
    } else {
        if (hasKey) {
            ImGui::TextColored(ui::readyText(), "Key configured for %s.", providerId.c_str());
        } else {
            ImGui::TextColored(ui::partialText(), "No key configured for %s.", providerId.c_str());
        }
        ImGui::SetNextItemWidth(210.0f);
        ImGui::InputText("##key", m_keyInput.data(), m_keyInput.capacity() + 1,
                         ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_Password,
                         InputTextResizeCallback, &m_keyInput);
        ImGui::SameLine();
        ImGui::BeginDisabled(m_keyInput.empty());
        if (ImGui::Button("Save key", ImVec2(80.0f, 0.0f))) {
            if (m_engine->credentials().save(providerId, m_keyInput)) {
                showToast("Key saved.");
                m_configError.clear();
            } else {
                m_configError = "Could not save the key.";
            }
            // Never keep the key around after use.
            SecureZeroMemory(m_keyInput.data(), m_keyInput.size());
            m_keyInput.clear();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!hasKey);
        if (ImGui::Button("Remove", ImVec2(80.0f, 0.0f))) {
            if (m_engine->credentials().remove(providerId)) {
                showToast("Key removed.");
                m_configError.clear();
            } else {
                m_configError = "Could not remove the key.";
            }
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled("Keys are protected with Windows DPAPI and never shown.");
    }
    ImGui::PopItemWidth();

    if (!m_configError.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::errorText());
        ImGui::TextWrapped("%s", m_configError.c_str());
        ImGui::PopStyleColor();
    }

    ImGui::SeparatorText("Connection");
    const bool canTestConnection = m_engine != nullptr && (!requiresKey || hasKey);
    ImGui::BeginDisabled(!canTestConnection || m_connectionFuture.valid());
    if (ImGui::Button("Test connection", ImVec2(140.0f, 0.0f))) {
        std::string key;
        if (requiresKey) {
            key = m_engine->credentials().load(providerId);
        }
        const std::string testProvider = providerId;
        const std::string testModel = modelId;
        m_connectionResult.clear();
        m_connectionResultSuccess = false;
        // Destructive only on an explicit click; runs off the UI thread so the
        // window never freezes during the provider timeout.
        m_connectionFuture = std::async(std::launch::async,
            [testProvider, testModel, key]() mutable {
                const ai::ConnectionTestResult result =
                    ai::testProviderConnection(testProvider, testModel, key);
                SecureZeroMemory(key.data(), key.size());
                return result;
            });
        SecureZeroMemory(key.data(), key.size());
    }
    ImGui::EndDisabled();
    if (!requiresKey) {
        ImGui::SameLine();
        ImGui::TextDisabled("Local provider - tested without a key.");
    } else if (!hasKey) {
        ImGui::SameLine();
        ImGui::TextDisabled("Save a key first.");
    }
    pollConnectionTest();
    if (!m_connectionResult.empty()) {
        ImGui::TextColored(
            m_connectionResultSuccess ? ui::readyText() : ui::errorText(),
            "%s", m_connectionResult.c_str());
    }

    ImGui::SeparatorText("Generation settings");
    renderGenerationSettings();

    ImGui::SeparatorText("Context controls (this request)");
    renderContextControls();
    if (ImGui::Button("Context preview...")) {
        m_openContextPreview = true;
        m_contextPreviewStale = true;
    }

    ImGui::SeparatorText("Setup help");
    ImGui::TextWrapped(
        "1. Choose a provider.  2. Pick or enter a model.  3. Save its API key.  "
        "4. Ask a question in the Ask tab.");

    ImGui::EndPopup();
}

// ============================================================================
// Tabs
// ============================================================================

void AssistantUI::renderAskTab()
{
    // Conversation title (a user-facing title, never the raw id).
    std::string title;
    if (m_conversations) {
        auto conversation = m_conversations->activeConversation();
        if (conversation) {
            title = conversation->title;
        }
    }
    ImGui::TextDisabled("%s", title.empty() ? "No active conversation" : title.c_str());

    renderStatusBanner();

    const float available = ImGui::GetContentRegionAvail().y;

    ImGui::BeginGroup();
    const float composerHeight = std::clamp(available * 0.55f, 120.0f, 190.0f);
    const float conversationHeight = std::max(80.0f, available - composerHeight);
    renderConversation(conversationHeight);
    renderComposer();
    ImGui::EndGroup();
}

// ============================================================================
// Status banner
// ============================================================================

void AssistantUI::renderStatusBanner()
{
    // Compact status: no token counter or keyboard footer in the floating
    // Assistant. Errors stay visible until the next request.
    if (m_state != UiState::Idle) {
        ImGui::TextColored(stateColor(), "%s", stateLabel());
    }
    if (!m_errorText.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::errorText());
        ImGui::TextWrapped("%s", m_errorText.c_str());
        ImGui::PopStyleColor();
    }
}

// ============================================================================
// Conversation transcript
// ============================================================================

void AssistantUI::renderConversation(float height)
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::conversationBackground());
    ImGui::BeginChild("##Conversation", ImVec2(0.0f, height), true);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::conversationBackground());

    for (size_t index = 0; index < m_displayMessages.size(); ++index) {
        const Message& message = m_displayMessages[index];
        ImGui::PushID(static_cast<int>(index));
        ImGui::Spacing();
        switch (message.role) {
        case ai::Role::User:
            ImGui::TextColored(ui::accentText(), "You");
            break;
        case ai::Role::Assistant:
            ImGui::TextColored(ui::readyText(), "Assistant");
            ImGui::SameLine();
            if (ImGui::SmallButton("Copy")) {
                copyToClipboard(message.content);
            }
            break;
        case ai::Role::System:
            ImGui::TextColored(ui::mutedText(), "System");
            break;
        }
        if (message.role == ai::Role::Assistant) {
            ui::renderMarkdown(message.content, m_markdownCopyHandler);
        } else {
            ImGui::TextWrapped("%s", message.content.c_str());
        }
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::PopID();
    }

    // Streaming answer in progress.
    if (m_state == UiState::Generating || m_state == UiState::Preparing) {
        ImGui::TextColored(ui::readyText(), "Assistant");
        if (!m_streamingText.empty()) {
            ui::renderMarkdown(m_streamingText, m_markdownCopyHandler);
        }
        streamingIndicator();
    }

    if (m_scrollToBottom) {
        ImGui::SetScrollHereY(1.0f);
        m_scrollToBottom = false;
    }

    ImGui::PopStyleColor();
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// ============================================================================
// Composer
// ============================================================================

void AssistantUI::renderComposer()
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui::cardBackground());
    ImGui::BeginChild("##Composer", ImVec2(0.0f, 0.0f), true);

    renderAttachments();

    const bool busy = m_engine != nullptr && m_engine->isBusy();
    const bool ready = m_engine != nullptr && m_conversations != nullptr;
    const bool hasText = !answered::trimAiProfileText(m_input).empty();

    if (m_focusComposer) {
        ImGui::SetKeyboardFocusHere();
        m_focusComposer = false;
    }

    // Multiline input with placeholder.
    const ImVec2 inputPos = ImGui::GetCursorScreenPos();
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool submitted = ImGui::InputTextMultiline(
        "##composerInput", m_input.data(), m_input.capacity() + 1,
        ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 3.5f),
        ImGuiInputTextFlags_CallbackResize |
        ImGuiInputTextFlags_EnterReturnsTrue |
        ImGuiInputTextFlags_AllowTabInput,
        InputTextResizeCallback, &m_input);
    if (m_input.empty()) {
        ImGui::GetWindowDrawList()->AddText(
            ImVec2(inputPos.x + 4.0f, inputPos.y + 4.0f),
            ImGui::GetColorU32(ImGuiCol_TextDisabled),
            "Ask anything from AI...");
    }

    // Action bar. Capture and attachment actions stay left; request actions
    // only appear when appropriate; Send becomes Stop while generating.
    if (ImGui::SmallButton("Snip")) {
        openWindowPicker(false);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Inspect")) {
        openWindowPicker(true);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Attach")) {
        const std::string path = openFileDialog(
            win32::isValidWindow(m_hwnd) ? m_hwnd : nullptr);
        if (!path.empty()) {
            addAttachment(path);
        }
    }

    if (!busy && m_hasLastRequest) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Regenerate")) {
            regenerateLast();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Continue")) {
            continueLast();
        }
    }

    const char* sendLabel = busy ? (m_cancelRequested ? "Stopping" : "Stop") : "Send";
    const float sendWidth = ImGui::CalcTextSize(sendLabel).x +
        ImGui::GetStyle().FramePadding.x * 2.0f + 8.0f;
    const float sendStart =
        ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - sendWidth;
    ImGui::SameLine();
    if (ImGui::GetCursorPosX() < sendStart) {
        ImGui::SetCursorPosX(sendStart);
    }
    if (busy) {
        ImGui::BeginDisabled(m_cancelRequested);
        if (ImGui::Button(sendLabel, ImVec2(sendWidth, 0.0f))) {
            cancelRequest();
        }
        ImGui::EndDisabled();
    } else {
        ImGui::BeginDisabled(!ready || !hasText);
        if (ImGui::Button("Send", ImVec2(sendWidth, 0.0f)) ||
            (submitted && hasText && ready)) {
            sendUserMessage();
        }
        ImGui::EndDisabled();
    }

    if (!m_engine) {
        ImGui::TextDisabled("AI engine not connected.");
    } else if (!m_conversations) {
        ImGui::TextDisabled("Conversation storage unavailable.");
    }

    renderWindowPicker();


    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// ============================================================================
// Capture preview, capture menu and window picker
// ============================================================================

void AssistantUI::releasePreviewTexture()
{
    if (m_previewTexture != nullptr) {
        m_previewTexture->Release();
        m_previewTexture = nullptr;
    }
    m_previewTexWidth = 0;
    m_previewTexHeight = 0;
}

void AssistantUI::ensurePreviewTexture()
{
    if (m_d3dDevice == nullptr) {
        return;
    }
    const std::vector<unsigned char>& pixels = m_pendingCapture.bgra;
    const int width = m_pendingCapture.width;
    const int height = m_pendingCapture.height;
    if (width <= 0 || height <= 0 ||
        pixels.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4u) {
        return;
    }
    if (m_previewTexture != nullptr && m_previewTexWidth == width &&
        m_previewTexHeight == height) {
        return;
    }
    releasePreviewTexture();

    // Convert BGRA to RGBA for a universally supported shader-resource format.
    std::vector<unsigned char> rgba(pixels.size());
    for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
        rgba[i] = pixels[i + 2];
        rgba[i + 1] = pixels[i + 1];
        rgba[i + 2] = pixels[i];
        rgba[i + 3] = pixels[i + 3];
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = rgba.data();
    data.SysMemPitch = static_cast<UINT>(width) * 4u;

    ID3D11Texture2D* texture = nullptr;
    if (FAILED(m_d3dDevice->CreateTexture2D(&desc, &data, &texture)) ||
        texture == nullptr) {
        return;
    }
    ID3D11ShaderResourceView* view = nullptr;
    const HRESULT hr = m_d3dDevice->CreateShaderResourceView(texture, nullptr, &view);
    texture->Release();
    if (FAILED(hr) || view == nullptr) {
        return;
    }
    m_previewTexture = view;
    m_previewTexWidth = width;
    m_previewTexHeight = height;
}

void AssistantUI::renderPendingPreview()
{
    if (m_pendingCapture.kind == PendingKind::None) {
        return;
    }
    if (m_pendingCapture.kind == PendingKind::Image) {
        ensurePreviewTexture();
    }

    const char* title = m_pendingCapture.kind == PendingKind::Inspection
        ? "Screen inspection preview"
        : "Screen capture preview";
    ImGui::SetNextWindowSize(ImVec2(720.0f, 560.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(title, nullptr, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }

    ImGui::Text("Source: %s",
                m_pendingCapture.sourceApplication.empty()
                    ? "unknown"
                    : m_pendingCapture.sourceApplication.c_str());
    ImGui::Text("Window: %s",
                m_pendingCapture.sourceTitle.empty()
                    ? "(unknown)"
                    : m_pendingCapture.sourceTitle.c_str());
    if (m_pendingCapture.width > 0 && m_pendingCapture.height > 0) {
        ImGui::Text("Dimensions: %d x %d", m_pendingCapture.width,
                    m_pendingCapture.height);
    }
    if (m_pendingCapture.kind == PendingKind::Inspection) {
        ImGui::Text("Nodes visited: %d%s", m_pendingCapture.inspectionNodes,
                    m_pendingCapture.inspectionTruncated ? " (truncated)" : "");
    }
    ImGui::TextDisabled(
        "Confirm attaches this to the composer. Nothing is sent until you press Send.");
    ImGui::Separator();

    if (m_pendingCapture.kind == PendingKind::Image) {
        if (m_previewTexture != nullptr) {
            float drawWidth = 0.0f;
            float drawHeight = 0.0f;
            const ImVec2 available = ImGui::GetContentRegionAvail();
            fitImageSize(m_pendingCapture.width, m_pendingCapture.height,
                         available.x, std::max(80.0f, available.y - 48.0f),
                         &drawWidth, &drawHeight);
            ImGui::Image(
                static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(m_previewTexture)),
                ImVec2(drawWidth, drawHeight));
        } else {
            ImGui::TextColored(ui::errorText(),
                               "Preview texture unavailable (renderer not connected).");
        }
    } else {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.10f, 0.10f, 0.12f, 1.0f));
        ImGui::BeginChild("##InspectionText",
                          ImVec2(0.0f, std::max(120.0f,
                              ImGui::GetContentRegionAvail().y - 40.0f)),
                          true);
        ImGui::TextUnformatted(m_pendingCapture.inspectionText.c_str());
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    ImGui::Separator();
    if (ImGui::Button("Retake", ImVec2(100.0f, 0.0f))) {
        retakePendingCapture();
    }
    ImGui::SameLine();
    if (ImGui::Button("Confirm", ImVec2(100.0f, 0.0f))) {
        confirmPendingCapture();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) {
        cancelPendingCapture();
    }

    ImGui::End();
}

void AssistantUI::renderWindowPicker()
{
    if (m_openWindowPicker) {
        ImGui::OpenPopup("Select an application window");
        m_openWindowPicker = false;
    }
    if (!ImGui::BeginPopupModal("Select an application window", nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }

    ImGui::TextDisabled(m_captureInspectMode
        ? "Select an external application window to inspect."
        : "Select an external application window to capture.");
    ImGui::TextDisabled("Answered's own windows are never listed.");
    ImGui::Separator();

    ImGui::BeginChild("##WindowList", ImVec2(540.0f, 300.0f), true);
    for (size_t i = 0; i < m_captureWindows.size(); ++i) {
        const ExternalWindowInfo& entry = m_captureWindows[i];
        const std::string app = entry.processName.empty()
            ? std::string("(unknown application)")
            : entry.processName;
        const std::string label = app + "  -  " + entry.title + "  [" +
            std::to_string(entry.width) + "x" + std::to_string(entry.height) + "]";
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable(label.c_str())) {
            // Revalidate immediately before use: windows can disappear or be
            // minimized between enumeration and selection.
            ExternalWindowInfo refreshed;
            std::string error;
            if (!revalidateExternalWindow(entry, &refreshed, &error)) {
                m_errorText = error;
                setState(UiState::Error);
            } else if (m_captureInspectMode) {
                startWindowInspection(refreshed);
            } else {
                startWindowCapture(refreshed);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopID();
    }
    if (m_captureWindows.empty()) {
        ImGui::TextDisabled("No eligible external windows found.");
    }
    ImGui::EndChild();

    if (ImGui::Button("Refresh")) {
        m_captureWindows = enumerateExternalWindows(::GetCurrentProcessId(), m_hwnd);
    }
    ImGui::SameLine();
    if (!m_captureInspectMode) {
        if (ImGui::Button("Full screen")) {
            startFullScreenCapture();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Region...")) {
            startRegionCapture();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
    }
    if (ImGui::Button("Cancel")) {
        ImGui::CloseCurrentPopup();
    }

    ImGui::EndPopup();
}

void AssistantUI::openWindowPicker(bool forInspection)
{
    m_captureInspectMode = forInspection;
    m_captureWindows = enumerateExternalWindows(::GetCurrentProcessId(), m_hwnd);
    m_openWindowPicker = true;
}

void AssistantUI::startWindowCapture(const ExternalWindowInfo& window)
{
    if (m_captureJob.running() || m_inspectionJob.running()) {
        m_errorText = "Another capture is still running.";
        setState(UiState::Error);
        return;
    }
    releasePreviewTexture();
    m_pendingCapture = PendingCapture{};
    m_pendingCapture.sourceWindow = window.handle;
    m_pendingCapture.sourceApplication = window.processName;
    m_pendingCapture.sourceTitle = window.title;
    m_captureFlow.begin();
    const HWND target = window.handle;
    m_captureJob.start([target]() { return captureWindow(target); });
}

void AssistantUI::startWindowInspection(const ExternalWindowInfo& window)
{
    if (m_captureJob.running() || m_inspectionJob.running()) {
        m_errorText = "Another capture is still running.";
        setState(UiState::Error);
        return;
    }
    releasePreviewTexture();
    m_pendingCapture = PendingCapture{};
    m_pendingCapture.sourceWindow = window.handle;
    m_pendingCapture.sourceApplication = window.processName;
    m_pendingCapture.sourceTitle = window.title;
    m_captureFlow.begin();
    const HWND target = window.handle;
    const InspectionLimits limits;
    m_inspectionJob.start([target, limits]() { return inspectWindow(target, limits); });
}

void AssistantUI::startFullScreenCapture()
{
    if (m_captureJob.running() || m_inspectionJob.running()) {
        m_errorText = "Another capture is still running.";
        setState(UiState::Error);
        return;
    }
    releasePreviewTexture();
    m_pendingCapture = PendingCapture{};
    m_captureFlow.begin();
    m_captureJob.start([]() {
        RECT rect{ GetSystemMetrics(SM_XVIRTUALSCREEN),
                   GetSystemMetrics(SM_YVIRTUALSCREEN),
                   GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
                   GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN) };
        return captureScreenRect(rect);
    });
}

void AssistantUI::startRegionCapture()
{
    releasePreviewTexture();
    m_pendingCapture = PendingCapture{};
    m_captureFlow.begin();
    m_captureOverlayActive = true;
    g_captureOverlay.startCapture(m_hwnd);
}

void AssistantUI::pollCaptureJobs()
{
    CaptureResult capture;
    if (m_captureJob.poll(&capture)) {
        if (!m_captureJob.lastFailure().empty()) {
            m_errorText = "Capture failed: " + m_captureJob.lastFailure();
            setState(UiState::Error);
            m_captureFlow.cancel();
        } else if (!capture.ok) {
            m_errorText = capture.error;
            setState(UiState::Error);
            m_captureFlow.cancel();
        } else {
            if (m_captureFlow.flow() == CaptureFlow::Selecting) {
                m_captureFlow.selectRegion(capture.width, capture.height);
            }
            if (m_pendingCapture.sourceApplication.empty()) {
                m_pendingCapture.sourceApplication = capture.sourceApplication;
            }
            if (m_pendingCapture.sourceTitle.empty()) {
                m_pendingCapture.sourceTitle = capture.sourceTitle;
            }
            m_pendingCapture.kind = PendingKind::Image;
            m_pendingCapture.bgra = std::move(capture.bgra);
            m_pendingCapture.png = std::move(capture.png);
            m_pendingCapture.width = capture.width;
            m_pendingCapture.height = capture.height;
            m_pendingCapture.timestampMs = capture.timestampMs;
        }
    }

    InspectionResult inspection;
    if (m_inspectionJob.poll(&inspection)) {
        if (!m_inspectionJob.lastFailure().empty()) {
            m_errorText = "Inspection failed: " + m_inspectionJob.lastFailure();
            setState(UiState::Error);
            m_captureFlow.cancel();
        } else if (!inspection.ok) {
            m_errorText = inspection.error;
            setState(UiState::Error);
            m_captureFlow.cancel();
        } else {
            if (m_captureFlow.flow() == CaptureFlow::Selecting) {
                m_captureFlow.selectRegion(std::max(1, inspection.width),
                                           std::max(1, inspection.height));
            }
            m_pendingCapture.kind = PendingKind::Inspection;
            m_pendingCapture.inspectionText = formatInspectionText(inspection);
            m_pendingCapture.inspectionNodes = inspection.nodesVisited;
            m_pendingCapture.inspectionTruncated = inspection.truncated;
            m_pendingCapture.sourceApplication = inspection.sourceApplication;
            m_pendingCapture.sourceTitle = inspection.sourceTitle;
            m_pendingCapture.width = inspection.width;
            m_pendingCapture.height = inspection.height;
            m_pendingCapture.timestampMs = inspection.timestampMs;
        }
    }
}

void AssistantUI::confirmPendingCapture()
{
    if (m_pendingCapture.kind == PendingKind::None) {
        return;
    }
    if (m_captureFlow.flow() == CaptureFlow::Preview) {
        m_captureFlow.confirm();
    }

    AttachmentSet::InMemoryAttachment attachment;
    const std::string appStem = ConversationExporter::safeFilenameStem(
        m_pendingCapture.sourceApplication.empty()
            ? std::string("app")
            : m_pendingCapture.sourceApplication);
    const std::string stamp = std::to_string(m_pendingCapture.timestampMs);
    attachment.sourceLabel = m_pendingCapture.sourceApplication;
    if (!m_pendingCapture.sourceTitle.empty()) {
        attachment.sourceLabel += " - " + m_pendingCapture.sourceTitle;
    }

    if (m_pendingCapture.kind == PendingKind::Image) {
        attachment.fileName = "snip_" + appStem + "_" + stamp + ".png";
        attachment.isImage = true;
        attachment.image.mimeType = "image/png";
        attachment.image.width = m_pendingCapture.width;
        attachment.image.height = m_pendingCapture.height;
        attachment.image.bytes = m_pendingCapture.png;
    } else {
        attachment.fileName = "inspect_" + appStem + "_" + stamp + ".txt";
        attachment.text = m_pendingCapture.inspectionText;
    }

    std::string error;
    if (!m_attachments.addInMemory(attachment, &error)) {
        m_attachError = error;
    } else {
        m_attachError.clear();
        m_contextPreviewStale = true;
        showToast("Attached. Press Send when ready.");
        m_focusComposer = true;
    }

    releasePreviewTexture();
    m_pendingCapture = PendingCapture{};
}

void AssistantUI::cancelPendingCapture()
{
    m_captureFlow.cancel();
    releasePreviewTexture();
    m_pendingCapture = PendingCapture{};
}

void AssistantUI::retakePendingCapture()
{
    const HWND sourceWindow = m_pendingCapture.sourceWindow;
    const bool wasInspection = m_pendingCapture.kind == PendingKind::Inspection;
    const bool wasRegion = m_pendingCapture.sourceIsRegion;

    releasePreviewTexture();
    m_captureFlow.retake();
    m_pendingCapture = PendingCapture{};

    if (wasRegion) {
        startRegionCapture();
        return;
    }

    ExternalWindowInfo stored;
    stored.handle = sourceWindow;
    ExternalWindowInfo refreshed;
    std::string error;
    if (sourceWindow != nullptr &&
        revalidateExternalWindow(stored, &refreshed, &error)) {
        if (wasInspection) {
            startWindowInspection(refreshed);
        } else {
            startWindowCapture(refreshed);
        }
    } else {
        openWindowPicker(wasInspection);
    }
}

// ============================================================================
// Provider connection test
// ============================================================================

void AssistantUI::pollConnectionTest()
{
    if (!m_connectionFuture.valid()) {
        return;
    }
    if (m_connectionFuture.wait_for(std::chrono::seconds(0)) !=
        std::future_status::ready) {
        ImGui::TextDisabled("Testing connection...");
        return;
    }
    const ai::ConnectionTestResult result = m_connectionFuture.get();
    m_connectionResultSuccess = result.success;
    m_connectionResult = result.success ? "Connection successful." : result.error;
}

// ============================================================================
// Context controls, generation settings, attachments
// ============================================================================

void AssistantUI::renderContextControls()
{
    bool changed = false;
    changed |= ImGui::Checkbox("Profile", &m_includeProfileInstructions);
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Personalization", &m_includePersonalization);
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Attachments", &m_includeAttachments);
    ImGui::SameLine();
    changed |= ImGui::Checkbox("History", &m_includeConversationHistory);
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Summary", &m_includeConversationSummary);
    if (changed) {
        m_contextPreviewStale = true;
    }
}

void AssistantUI::renderGenerationSettings()
{
    ImGui::Checkbox("Override temperature", &m_temperatureEnabled);
    ImGui::BeginDisabled(!m_temperatureEnabled);
    ImGui::SliderFloat("Temperature", &m_temperature, 0.0f, 2.0f, "%.2f");
    ImGui::EndDisabled();

    ImGui::SetNextItemWidth(140.0f);
    ImGui::InputInt("Max tokens", &m_maxTokens);
    if (m_maxTokens < 0) {
        m_maxTokens = 0;
    }
    ImGui::TextDisabled("Max tokens 0 = provider default.");
}

void AssistantUI::renderAttachments()
{
    if (m_attachments.empty()) {
        return;
    }
    ImGui::TextDisabled("Attachments (%d):", static_cast<int>(m_attachments.size()));
    const auto& items = m_attachments.items();
    int removeIndex = -1;
    for (size_t i = 0; i < items.size(); ++i) {
        const Attachment& item = items[i];
        // Only the file name is shown: local source paths are never exposed.
        const std::string label =
            item.fileName.empty() ? std::string("attachment") : item.fileName;
        ImGui::BulletText("%s", label.c_str());
        if (item.isImage && item.image.valid()) {
            ImGui::SameLine();
            ImGui::TextDisabled("(%dx%d %s)", item.image.width, item.image.height,
                               item.image.mimeType.c_str());
        } else if (!item.text.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("(text, %d chars)",
                               static_cast<int>(item.text.size()));
        }
        if (!item.sourceLabel.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("- %s", item.sourceLabel.c_str());
        }
        if (!item.ok()) {
            ImGui::SameLine();
            ImGui::TextColored(ui::errorText(), "(error)");
        }
        ImGui::SameLine();
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::SmallButton("Remove")) {
            // Defer: erasing while iterating would invalidate `items`.
            removeIndex = static_cast<int>(i);
        }
        ImGui::PopID();
    }
    if (removeIndex >= 0) {
        removeAttachment(static_cast<size_t>(removeIndex));
    }
    if (!m_attachError.empty()) {
        ImGui::TextColored(ui::errorText(), "%s", m_attachError.c_str());
    }
    ImGui::Separator();
}

void AssistantUI::renderAttachButton()
{
    if (ImGui::SmallButton("Attach...")) {
        const std::string path = openFileDialog(
            win32::isValidWindow(m_hwnd) ? m_hwnd : nullptr);
        if (!path.empty()) {
            addAttachment(path);
        }
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Attached documents are sent as context when enabled.");
}

void AssistantUI::addAttachment(const std::string& path)
{
    std::string error;
    const bool ok = m_attachments.add(path, &error);
    if (!error.empty()) {
        m_attachError = error;
    } else {
        m_attachError.clear();
    }
    (void)ok;
    m_contextPreviewStale = true;
}

void AssistantUI::removeAttachment(size_t index)
{
    m_attachments.remove(index);
    m_contextPreviewStale = true;
}

void AssistantUI::clearAttachments()
{
    m_attachments.clear();
    m_contextPreviewStale = true;
}

std::string AssistantUI::attachmentContext() const
{
    return m_attachments.buildContext();
}

// ============================================================================
// Context preview
// ============================================================================

void AssistantUI::renderContextPreview()
{
    if (!m_openContextPreview) {
        return;
    }

    ImGui::SetNextWindowSize(ImVec2(ImGui::GetIO().DisplaySize.x * 0.8f,
                                     ImGui::GetIO().DisplaySize.y * 0.8f),
                             ImGuiCond_FirstUseEver);

    if (!ImGui::Begin("Context Preview", &m_openContextPreview)) {
        ImGui::End();
        return;
    }

    // Refresh while the window is open so the shown context is never older
    // than the last input change.
    if (m_contextPreviewStale) {
        buildContextPreview();
    }

    if (m_contextPreviewStale) {
        ImGui::TextColored(ui::errorText(),
                           "STALE - inputs changed since this preview was built.");
    } else {
        ImGui::TextColored(ui::readyText(),
                           "CURRENT - this is exactly the context the next request will send.");
    }

    ImGui::TextUnformatted(("Provider: " + configuredProviderId()).c_str());
    ImGui::SameLine();
    ImGui::TextUnformatted(("Model: " + configuredModelId()).c_str());
    ImGui::TextUnformatted(("Profile: " + activeProfileName()).c_str());
    ImGui::Text("Image attachments: %d (sent as binary image input, not text)",
                static_cast<int>(m_attachments.imageItems().size()));
    ImGui::Separator();

    const ContextPlan& plan = m_lastPrepared.plan;

    ImGui::TextDisabled("System instructions (sent as-is):");
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.1f, 0.1f, 0.2f, 1.0f));
    ImGui::BeginChild("##SystemSent", ImVec2(0.0f, 80.0f), true);
    ImGui::TextUnformatted(m_lastPrepared.systemInstructions.c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::TextDisabled("User context (sent with the request):");
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.1f, 0.1f, 0.2f, 1.0f));
    ImGui::BeginChild("##UserContextSent", ImVec2(0.0f, 120.0f), true);
    ImGui::TextUnformatted(m_lastPrepared.userContext.c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::Separator();
    ImGui::Text("Input budget: %zu (output reserve: %zu)",
                plan.inputBudget, plan.outputReserve);
    ImGui::Text("Used: %zu bytes | estimated tokens: %zu (approx. 4 chars/token)",
                plan.usedChars, ContextBudget::estimateTokens(plan.usedChars));
    if (plan.promptExceedsBudget) {
        ImGui::TextColored(ui::errorText(),
                           "The current prompt exceeds the input budget on its own; "
                           "it is preserved in full and optional layers are omitted.");
    }

    const ContextBuildResult& res = m_lastContextResult;

    ImGui::Text("Included sources:");
    for (const auto& src : res.includedSources) {
        ImGui::BulletText("%s", src.c_str());
    }

    if (!res.excludedSources.empty()) {
        ImGui::Text("Excluded / truncated sources:");
        for (const auto& src : res.excludedSources) {
            ImGui::BulletText("%s", src.c_str());
        }
    }

    if (!res.validationErrors.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.0f, 0.0f, 1.0f),
                           "Validation errors:");
        ImGui::TextWrapped("%s", res.validationErrors.c_str());
    }

    ImGui::End();
}

// Phase 9E-Fix: the single source of truth shared by the preview and the
// outgoing request. Runs the ContextBuilder budget plan once and derives
// both the transmitted fields and the diagnostic result from it.
AssistantUI::PreparedContext AssistantUI::prepareContext() const
{
    PreparedContext prepared;

    // System instructions: active profile, gated by the profile toggle.
    std::string systemInstructions;
    if (m_profiles) {
        auto profile = m_profiles->activeProfile();
        systemInstructions = answered::SystemPromptBuilder::build(
            profile ? &profile.value() : nullptr);
    }
    if (!m_includeProfileInstructions) {
        systemInstructions.clear();
    }

    // Optional layers, each gated by its toggle. The personalization text is
    // empty when the stored enabled flag is off, so the toggle and the flag
    // must both allow the layer.
    std::string personalization;
    if (m_includePersonalization) {
        personalization = answered::to_utf8(
            ConfigManager::get().personalizationContextText());
    }
    std::string attachmentContext;
    if (m_includeAttachments && !m_attachments.empty()) {
        attachmentContext = m_attachments.buildContext();
    }
    std::string conversationSummary;
    size_t historyChars = 0;
    if (m_conversations) {
        auto conversation = m_conversations->activeConversation();
        if (conversation) {
            historyChars = conversation->messages.size() * 50;
            if (m_includeConversationSummary && !conversation->id.empty()) {
                conversationSummary = m_conversations->getSummary(conversation->id);
            }
        }
    }

    ContextBudget budget;
    budget.setMaxInput(kDefaultMaxInputTokens);
    budget.setMaxOutput(kDefaultMaxOutputTokens);
    budget.setReserve(true, 1024);

    prepared.plan = answered::ContextBuilder::plan(
        systemInstructions,
        answered::trimAiProfileText(m_input),
        attachmentContext,
        personalization,
        historyChars,
        conversationSummary,
        budget);

    prepared.systemInstructions = prepared.plan.systemInstructions;

    // The transmitted user context contains only the budgeted layers, so the
    // request can never carry more than the plan accounted for.
    if (prepared.plan.personalizationIncluded) {
        prepared.userContext += "\nPERSONALIZATION_START\n" +
            prepared.plan.personalization + "\nPERSONALIZATION_END";
    }
    if (prepared.plan.attachmentsIncluded) {
        prepared.userContext += "\nDOC_START\n" +
            prepared.plan.attachments + "\nDOC_END";
    }
    if (prepared.plan.summaryIncluded) {
        prepared.userContext += "\nSUMMARY_START\n" +
            prepared.plan.summary + "\nSUMMARY_END";
    }

    return prepared;
}

// Cheap change detector over every input that affects request construction.
// Hashing avoids rebuilding the preview on every frame.
uint64_t AssistantUI::contextFingerprint() const
{
    std::string material;
    material += m_input;
    material += m_includeProfileInstructions ? '1' : '0';
    material += m_includePersonalization ? '1' : '0';
    material += m_includeAttachments ? '1' : '0';
    material += m_includeConversationHistory ? '1' : '0';
    material += m_includeConversationSummary ? '1' : '0';
    material += m_attachments.size() >= 10 ? 'x' : static_cast<char>('0' + m_attachments.size());
    material += std::to_string(m_attachments.totalTextChars());
    // Image bytes affect the outgoing request even though they carry no text.
    for (const Attachment* image : m_attachments.imageItems()) {
        material += std::to_string(image->image.width) + "x" +
                    std::to_string(image->image.height) + ":" +
                    std::to_string(image->image.bytes.size());
    }
    if (m_profiles) {
        material += m_profiles->activeProfileId();
    }
    material += ConfigManager::get().getPersonalizationEnabled() ? '1' : '0';
    material += answered::to_utf8(ConfigManager::get().getPersonalizationResume());
    material += answered::to_utf8(ConfigManager::get().getPersonalizationSkills());
    material += answered::to_utf8(
        ConfigManager::get().getPersonalizationProjectBackground());
    material += answered::to_utf8(
        ConfigManager::get().getPersonalizationCustomInstructions());
    material += std::to_string(ConfigManager::get().getPersonalizationMaxChars());
    material += m_activeConversationId;
    if (m_conversations) {
        auto conversation = m_conversations->activeConversation();
        if (conversation) {
            material += std::to_string(conversation->messages.size());
            material += m_conversations->getSummary(conversation->id);
        }
    }
    material += configuredProviderId();
    material += configuredModelId();
    material += m_temperatureEnabled ? '1' : '0';
    material += std::to_string(m_temperature);
    material += std::to_string(m_maxTokens);
    material += std::to_string(kDefaultMaxInputTokens);
    material += std::to_string(kDefaultMaxOutputTokens);
    return static_cast<uint64_t>(std::hash<std::string>{}(material));
}

// Helper: builds the preview from the same PreparedContext the send path uses.
void AssistantUI::buildContextPreview()
{
    m_lastPrepared = prepareContext();
    m_lastContextResult = m_lastPrepared.plan.result;
    m_contextFingerprint = contextFingerprint();
    m_contextPreviewStale = false;
}

// ============================================================================
// Sending requests
// ============================================================================

void AssistantUI::submitRequest(ai::Request request)
{
    if (!m_engine) {
        m_errorText = "AI engine not connected. No response was generated.";
        setState(UiState::Error);
        return;
    }

    request.cancellation = std::make_shared<ai::CancellationToken>();
    request.timeoutMs = 60000;

    // Keep a snapshot for Regenerate/Continue/Retry.
    m_lastRequest = request;
    m_hasLastRequest = true;

    const uint64_t requestId = m_engine->submit(std::move(request));
    if (requestId == 0) {
        m_errorText = "The request was rejected (the engine is busy or shutting down).";
        setState(UiState::Error);
        m_requestConversationId.clear();
        return;
    }

    m_requestId = requestId;
    m_cancelRequested = false;
    m_streamingText.clear();
    m_scrollToBottom = true;
    m_contextPreviewStale = true;
}

void AssistantUI::sendUserMessage()
{
    const std::string text = answered::trimAiProfileText(m_input);
    if (text.empty()) {
        return;
    }
    if (!m_engine) {
        m_errorText = "AI engine not connected. No response was generated.";
        setState(UiState::Error);
        return;
    }
    if (!m_conversations) {
        m_errorText = "Conversation storage is unavailable.";
        setState(UiState::Error);
        return;
    }
    if (m_engine->isBusy()) {
        showToast("A request is already in progress");
        return;
    }

    const std::string conversationId = m_conversations->activeConversationId();
    const std::optional<ai::Conversation> existingConversation =
        m_conversations->find(conversationId);
    if (!existingConversation) {
        m_errorText = "The active conversation no longer exists.";
        setState(UiState::Error);
        refreshActiveConversation();
        return;
    }

    // Resolve provider/model/generation settings before persisting anything so
    // an image the selected model cannot accept is rejected without side
    // effects. Precedence: explicit request controls > conversation overrides
    // > global defaults.
    std::optional<double> requestTemperature;
    if (m_temperatureEnabled) {
        requestTemperature = static_cast<double>(m_temperature);
    }
    std::optional<int> requestMaxTokens;
    if (m_maxTokens > 0) {
        requestMaxTokens = m_maxTokens;
    }
    const EffectiveAiSettings effective = resolveEffectiveAiSettings(
        ConfigManager::get().getSettings(),
        &existingConversation.value(),
        m_engine->registry(),
        requestTemperature,
        requestMaxTokens);

    // Collect image attachments as binary data. A path is never sent.
    std::vector<ai::ImageAttachment> images;
    if (m_includeAttachments) {
        for (const Attachment* item : m_attachments.imageItems()) {
            if (!item->image.valid()) {
                continue;
            }
            ai::ImageAttachment image;
            image.mimeType = item->image.mimeType;
            image.width = item->image.width;
            image.height = item->image.height;
            image.bytes = item->image.bytes;
            images.push_back(std::move(image));
        }
    }
    if (!images.empty()) {
        if (images.size() > ai::kMaxImagesPerRequest) {
            m_errorText = "Too many images attached (maximum 4 per request). "
                          "Remove some images before sending.";
            setState(UiState::Error);
            return;
        }
        const ai::Provider* provider = m_engine->registry().find(effective.providerId);
        if (provider == nullptr || !provider->supportsImageForModel(effective.modelId)) {
            m_errorText = "The selected provider/model does not support image input. "
                          "Remove the image or choose a vision-capable model. "
                          "Nothing was sent.";
            setState(UiState::Error);
            return;
        }
    }

    std::string error;
    if (!m_conversations->appendMessage(
            conversationId, ai::ChatMessage{ai::Role::User, text}, &error)) {
        m_errorText = "Could not save your message: " + error;
        setState(UiState::Error);
        return;
    }

    const std::optional<ai::Conversation> conversation =
        m_conversations->find(conversationId);
    if (!conversation) {
        m_errorText = "The active conversation no longer exists.";
        setState(UiState::Error);
        refreshActiveConversation();
        return;
    }

    // Phase 9E-Fix: prepare the exact context once. The preview and the
    // outgoing request both use this single result, so they cannot drift.
    const PreparedContext prepared = prepareContext();
    const uint64_t preparedFingerprint = contextFingerprint();

    m_input.clear();
    m_errorText.clear();
    m_cancelRequested = false;
    m_streamingText.clear();
    m_requestConversationId = conversationId;
    m_scrollToBottom = true;
    setState(UiState::Preparing);
    refreshActiveConversation();

    ai::Request request;
    request.conversationId = conversationId;

    request.providerId = effective.providerId;
    request.model = effective.modelId;
    request.temperature = effective.temperature;
    request.maxTokens = effective.maxTokens;

    // Make fallbacks and dropped values visible instead of switching quietly.
    if (effective.providerFallback && !effective.providerNote.empty()) {
        showToast(effective.providerNote);
    } else if (effective.modelFallback && !effective.modelNote.empty()) {
        showToast(effective.modelNote);
    }
    for (const std::string& warning : effective.warnings) {
        showToast(warning);
    }

    // Snapshot the conversation: user/assistant turns with real content.
    // System notices are local-only and are not sent to the provider.
    for (const ai::ChatMessage& chat : conversation->messages) {
        if (chat.role == ai::Role::System || chat.content.empty()) {
            continue;
        }
        request.messages.push_back(chat);
    }
    // History cap. When the budget plan could not fit the history layer at
    // all, only the current prompt (last message) is kept.
    size_t keepMessages = kMaxRequestMessages;
    if (prepared.plan.historyOmitted) {
        keepMessages = 1;
    }
    if (request.messages.size() > keepMessages) {
        request.messages.erase(request.messages.begin(),
                               request.messages.end() - keepMessages);
    }

    // Exactly the budgeted context: the preview shows what is sent.
    request.userContext = prepared.userContext;
    request.systemInstructions = prepared.systemInstructions;
    request.images = std::move(images);

    // Record the exact sent context as the current preview state. The next
    // frame's fingerprint check marks it stale once the composer changes.
    m_lastPrepared = prepared;
    m_lastContextResult = prepared.plan.result;
    m_contextFingerprint = preparedFingerprint;
    m_contextPreviewStale = false;

    submitRequest(std::move(request));
}

void AssistantUI::regenerateLast()
{
    if (!m_hasLastRequest || !m_engine || m_engine->isBusy()) {
        return;
    }
    ai::Request request = m_lastRequest;
    request.id = 0;
    m_streamingText.clear();
    m_requestConversationId = request.conversationId;
    submitRequest(std::move(request));
}

void AssistantUI::continueLast()
{
    if (!m_hasLastRequest || !m_engine || m_engine->isBusy()) {
        return;
    }
    ai::Request request = m_lastRequest;
    request.id = 0;
    const ai::ChatMessage continuation{ai::Role::User,
        "Continue from where you left off."};
    request.messages.push_back(continuation);
    if (m_conversations && !request.conversationId.empty()) {
        std::string error;
        m_conversations->appendMessage(request.conversationId, continuation, &error);
    }
    m_streamingText.clear();
    m_requestConversationId = request.conversationId;
    submitRequest(std::move(request));
}

void AssistantUI::retryLast()
{
    regenerateLast();
}

// ============================================================================
// Engine events
// ============================================================================

void AssistantUI::pollEngineEvents()
{
    if (!m_engine) {
        return;
    }

    const std::vector<ai::StreamEvent> events = m_engine->pollEvents();
    for (const ai::StreamEvent& event : events) {
        // Interview requests share the engine but have their own stream
        // consumer. Routing by request id keeps late interview events out of
        // the chat transcript.
        if (m_interviewUI && m_interviewUI->handlesRequest(ai::eventRequestId(event))) {
            m_interviewUI->onEngineEvent(event);
            continue;
        }
        if (m_audioTab && m_audioTab->handlesRequest(ai::eventRequestId(event))) {
            m_audioTab->onEngineEvent(event);
            continue;
        }
        switch (event.type) {
        case ai::StreamEvent::Type::Started:
            setState(UiState::Generating);
            break;
        case ai::StreamEvent::Type::TextDelta:
            m_streamingText += event.delta.delta;
            m_scrollToBottom = true;
            break;
        case ai::StreamEvent::Type::Completed:
            m_streamingText.clear();
            persistAssistantMessage(m_requestConversationId, event.completed.text);
            setState(UiState::Completed);
            finishRequest();
            break;
        case ai::StreamEvent::Type::Error:
            m_errorText = event.error.error.userMessage.empty()
                ? event.error.error.detail
                : event.error.error.userMessage;
            setState(UiState::Error);
            finishRequest();
            break;
        case ai::StreamEvent::Type::Cancelled:
            setState(UiState::Cancelled);
            finishRequest();
            break;
        }
    }
}

void AssistantUI::cancelRequest()
{
    if (m_engine && m_requestId != 0) {
        m_engine->cancel(m_requestId);
        m_cancelRequested = true;
    }
}

void AssistantUI::finishRequest()
{
    m_requestId = 0;
    m_cancelRequested = false;
    m_requestConversationId.clear();
    refreshActiveConversation();
    m_focusComposer = true; // keep typing without reaching for the mouse
}

void AssistantUI::persistAssistantMessage(const std::string& conversationId,
                                          const std::string& text)
{
    if (!m_conversations || conversationId.empty() || text.empty()) {
        return;
    }
    std::string error;
    if (!m_conversations->appendMessage(
            conversationId, ai::ChatMessage{ai::Role::Assistant, text}, &error)) {
        m_errorText = "Could not save the answer: " + error;
    }
}

void AssistantUI::persistSystemNotice(const std::string& conversationId,
                                      const std::string& text)
{
    if (!m_conversations || conversationId.empty() || text.empty()) {
        return;
    }
    std::string error;
    m_conversations->appendMessage(
        conversationId, ai::ChatMessage{ai::Role::System, text}, &error);
}

// ============================================================================
// Conversation management
// ============================================================================

void AssistantUI::refreshActiveConversation()
{
    if (!m_conversations) {
        return;
    }
    m_activeConversationId = m_conversations->activeConversationId();
    m_displayMessages.clear();
    auto conversation = m_conversations->activeConversation();
    if (conversation) {
        m_displayMessages = conversation->messages;
    }
}

void AssistantUI::createConversation()
{
    if (!m_conversations) {
        return;
    }
    std::string newId;
    std::string error;
    if (m_conversations->createConversation(
            "New Conversation",
            m_profiles ? m_profiles->activeProfileId() : std::string{},
            configuredProviderId(),
            configuredModelId(),
            &newId, &error)) {
        m_conversations->setActiveConversation(newId, &error);
        refreshActiveConversation();
        m_contextPreviewStale = true;
    } else if (!error.empty()) {
        showToast(error);
    }
}

void AssistantUI::setActiveConversation(const std::string& id)
{
    if (!m_conversations) {
        return;
    }
    std::string error;
    if (!m_conversations->setActiveConversation(id, &error) && !error.empty()) {
        showToast(error);
    }
    refreshActiveConversation();
    m_contextPreviewStale = true;
    m_focusComposer = true; // keyboard focus returns to the composer
}

void AssistantUI::requestDeleteConversation(const std::string& id,
                                            const std::string& title)
{
    m_deleteTargetId = id;
    m_deleteTargetTitle = title;
    m_openDeletePopup = true;
}

void AssistantUI::deleteConversation(const std::string& id)
{
    if (!m_conversations) {
        return;
    }
    std::string error;
    if (!m_conversations->deleteConversation(id, &error) && !error.empty()) {
        showToast(error);
    }
    refreshActiveConversation();
    m_contextPreviewStale = true;
}

void AssistantUI::clearConversation()
{
    if (!m_conversations) {
        return;
    }
    std::string error;
    if (!m_conversations->clearConversation(m_activeConversationId, &error) && !error.empty()) {
        showToast(error);
    }
    refreshActiveConversation();
    m_contextPreviewStale = true;
}

// ============================================================================
// Actions
// ============================================================================

void AssistantUI::copyToClipboard(const std::string& text)
{
    ImGui::SetClipboardText(text.c_str());
}

void AssistantUI::copyConversation()
{
    if (m_displayMessages.empty()) {
        showToast("Nothing to copy");
        return;
    }
    std::string text;
    for (const Message& message : m_displayMessages) {
        const char* role = message.role == ai::Role::User ? "User"
            : message.role == ai::Role::Assistant ? "Assistant" : "System";
        if (!text.empty()) {
            text += "\n\n";
        }
        text += std::string("[") + role + "]\n" + message.content;
    }
    copyToClipboard(text);
    showToast("Conversation copied");
}

void AssistantUI::exportActiveConversation()
{
    if (!m_conversations) {
        return;
    }
    exportConversation(m_conversations->activeConversationId());
}

void AssistantUI::exportConversation(const std::string& conversationId)
{
    if (!m_conversations || conversationId.empty()) {
        return;
    }
    const std::optional<ai::Conversation> conversation =
        m_conversations->find(conversationId);
    if (!conversation) {
        showToast("Conversation not found");
        return;
    }
    if (m_exportFuture.valid()) {
        showToast("An export is already in progress");
        return;
    }

    const std::string stem = ConversationExporter::safeFilenameStem(conversation->title);
    const std::string path = saveFileDialog(
        win32::isValidWindow(m_hwnd) ? m_hwnd : nullptr, stem + ".md");
    if (path.empty()) {
        return;
    }

    const ai::Conversation conversationCopy = conversation.value();
    std::string profileName;
    if (m_profiles && !conversationCopy.profileId.empty()) {
        auto profile = m_profiles->find(conversationCopy.profileId);
        if (profile) {
            profileName = profile->name;
        }
    }

    m_exportFuture = std::async(std::launch::async,
        [conversationCopy, path, profileName]() -> ExportResult {
            ExportResult result;
            result.path = path;
            std::string error;
            result.ok = ConversationExporter::exportConversation(
                conversationCopy, path, profileName, &error);
            result.error = error;
            return result;
        });
}

void AssistantUI::showToast(std::string text)
{
    m_toast = std::move(text);
    m_toastUntil = nowSeconds() + 3.0;
}

// ============================================================================
// State helpers
// ============================================================================

void AssistantUI::setState(UiState state)
{
    m_state = state;
}

const char* AssistantUI::stateLabel() const
{
    switch (m_state) {
    case UiState::Idle:       return "Idle";
    case UiState::Preparing:  return "Preparing...";
    case UiState::Generating: return "Generating...";
    case UiState::Completed:  return "Completed";
    case UiState::Error:      return "Error";
    case UiState::Cancelled:  return "Cancelled";
    }
    return "Idle";
}

ImVec4 AssistantUI::stateColor() const
{
    switch (m_state) {
    case UiState::Generating:
    case UiState::Preparing:
        return ui::partialText();
    case UiState::Completed:
        return ui::readyText();
    case UiState::Error:
        return ui::errorText();
    case UiState::Cancelled:
        return ui::mutedText();
    case UiState::Idle:
        break;
    }
    return ui::mutedText();
}

// ============================================================================
// Configuration helpers
// ============================================================================

void AssistantUI::saveProviderSelection(const std::string& providerId)
{
    ConfigManager& config = ConfigManager::get();
    SettingsData settings = config.getSettings();
    settings.m_aiProvider = answered::from_utf8(providerId);
    config.setSettings(settings);
    // Per-conversation switching: the active conversation remembers its
    // provider so later sends use it regardless of the global default.
    if (m_conversations && !m_activeConversationId.empty()) {
        std::string error;
        if (!m_conversations->setConversationAi(
                m_activeConversationId, {}, providerId, {}, &error) && !error.empty()) {
            m_configError = error;
        }
        refreshActiveConversation();
    }
    showToast("Provider set to " + providerId);
}

void AssistantUI::saveModelSelection(const std::string& modelId)
{
    if (answered::trimAiProfileText(modelId).empty()) {
        m_configError = "Enter a model id first.";
        return;
    }
    ConfigManager& config = ConfigManager::get();
    SettingsData settings = config.getSettings();
    settings.m_aiModel = answered::from_utf8(modelId);
    config.setSettings(settings);
    if (m_conversations && !m_activeConversationId.empty()) {
        std::string error;
        if (!m_conversations->setConversationAi(
                m_activeConversationId, {}, {}, modelId, &error) && !error.empty()) {
            m_configError = error;
        }
        refreshActiveConversation();
    }
    m_configError.clear();
    showToast("Model set to " + modelId);
}

void AssistantUI::saveProfileSelection(const std::string& profileId)
{
    if (!m_profiles) {
        return;
    }
    std::string error;
    if (!m_profiles->setActiveProfile(profileId, &error) && !error.empty()) {
        m_configError = error;
    } else {
        if (m_conversations && !m_activeConversationId.empty()) {
            std::string conversationError;
            m_conversations->setConversationAi(
                m_activeConversationId, profileId, {}, {}, &conversationError);
            refreshActiveConversation();
        }
        showToast("Profile switched");
    }
}

bool AssistantUI::providerRequiresApiKey(const std::string& providerId) const
{
    if (!m_engine) {
        return false;
    }
    const ai::Provider* provider = m_engine->registry().find(providerId);
    return provider != nullptr && provider->requiresApiKey();
}

bool AssistantUI::providerHasApiKey(const std::string& providerId) const
{
    return m_engine != nullptr && m_engine->credentials().exists(providerId);
}

std::string AssistantUI::activeProfileName() const
{
    if (!m_profiles) {
        return {};
    }
    auto profile = m_profiles->activeProfile();
    return profile ? profile->name : std::string{};
}

std::string AssistantUI::configuredProviderId() const
{
    return answered::to_utf8(ConfigManager::get().getSettings().m_aiProvider);
}

std::string AssistantUI::configuredModelId() const
{
    return answered::to_utf8(ConfigManager::get().getSettings().m_aiModel);
}

void AssistantUI::loadMicrophones()
{
    // Device enumeration is intentionally not connected in this build; the
    // Listen tab stays in its honest not-connected state.
    m_microphonesLoaded = true;
}

// ============================================================================
// Sidebar
// ============================================================================

void AssistantUI::renderSidebar(float height)
{
    if (!m_conversations) {
        ImGui::TextDisabled("Conversations unavailable.");
        return;
    }

    if (ImGui::Button("+ New", ImVec2(-FLT_MIN, 0.0f))) {
        createConversation();
    }

    ImGui::SetNextItemWidth(-(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x));
    ImGui::InputTextWithHint("##search", "Search...", m_search.data(),
                             m_search.capacity() + 1,
                             ImGuiInputTextFlags_CallbackResize,
                             InputTextResizeCallback, &m_search);
    ImGui::SameLine();
    if (ImGui::Button("x", ImVec2(ImGui::GetFrameHeight(), 0.0f))) {
        m_search.clear();
    }

    if (ImGui::Checkbox("Content", &m_searchContent)) {
        m_lastSearch.clear(); // force a re-run with the new search mode
    }
    ImGui::SameLine();
    ImGui::Checkbox("Archived", &m_showArchived);

    const bool searching = !m_search.empty();
    if (searching && m_search != m_lastSearch) {
        // Title-only or title+content search, depending on the checkbox.
        m_searchResults = m_conversations->searchConversations(m_search, !m_searchContent);
        m_lastSearch = m_search;
    }
    if (searching) {
        ImGui::TextDisabled("%d match(es)", static_cast<int>(m_searchResults.size()));
    }

    ImGui::Separator();

    const float reserved = ImGui::GetFrameHeight() * 4.0f + 140.0f;
    const float listHeight = std::max(50.0f, height - reserved);
    ImGui::BeginChild("##ConversationList", ImVec2(0.0f, listHeight), false);
    renderConversationList();
    ImGui::EndChild();
}

void AssistantUI::renderConversationList()
{
    if (!m_conversations) {
        return;
    }

    const std::vector<ConversationSummary> all = m_conversations->summaries();
    const bool searching = !m_search.empty();
    const float rowWidth = ImGui::GetContentRegionAvail().x;

    int shown = 0;
    for (const ConversationSummary& summary : all) {
        if (!m_showArchived && summary.archived) {
            continue;
        }
        if (searching &&
            std::find(m_searchResults.begin(), m_searchResults.end(), summary.id) ==
                m_searchResults.end()) {
            continue;
        }
        ++shown;

        ImGui::PushID(summary.id.c_str());

        // Inline rename editor.
        if (m_renameId == summary.id) {
            ImGui::SetNextItemWidth(rowWidth - 60.0f);
            const bool entered = ImGui::InputText(
                "##rename", m_renameBuffer.data(), m_renameBuffer.capacity() + 1,
                ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_EnterReturnsTrue,
                InputTextResizeCallback, &m_renameBuffer);
            if (m_focusRename) {
                ImGui::SetKeyboardFocusHere(-1);
                m_focusRename = false;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("OK") || entered) {
                std::string error;
                if (!m_conversations->renameConversation(summary.id, m_renameBuffer, &error) &&
                    !error.empty()) {
                    showToast(error);
                }
                m_renameId.clear();
                m_renameBuffer.clear();
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("X")) {
                m_renameId.clear();
                m_renameBuffer.clear();
            }
            ImGui::PopID();
            continue;
        }

        const bool active = (summary.id == m_activeConversationId);
        std::string title = summary.title.empty() ? "(untitled)" : summary.title;
        if (summary.pinned) {
            title = "* " + title;
        }
        if (summary.archived) {
            title = "(archived) " + title;
        }
        const std::string label = ellipsize(title, rowWidth - 8.0f);
        if (ImGui::Selectable(label.c_str(), active)) {
            setActiveConversation(summary.id);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s\n%d message(s)", summary.title.c_str(),
                              static_cast<int>(summary.messageCount));
        }
        if (ImGui::BeginPopupContextItem("##context")) {
            if (ImGui::MenuItem("Rename")) {
                m_renameId = summary.id;
                m_renameBuffer = summary.title;
                m_focusRename = true;
            }
            if (ImGui::MenuItem("Copy")) {
                setActiveConversation(summary.id);
                copyConversation();
            }
            if (ImGui::MenuItem("Export...")) {
                exportConversation(summary.id);
            }
            if (ImGui::MenuItem(summary.pinned ? "Unpin" : "Pin")) {
                std::string error;
                if (!m_conversations->setPinned(summary.id, !summary.pinned, &error) &&
                    !error.empty()) {
                    showToast(error);
                }
            }
            if (ImGui::MenuItem(summary.archived ? "Unarchive" : "Archive")) {
                std::string error;
                if (!m_conversations->setArchived(summary.id, !summary.archived, &error) &&
                    !error.empty()) {
                    showToast(error);
                }
            }
            ImGui::Separator();
            ImGui::BeginDisabled(all.size() <= 1);
            if (ImGui::MenuItem("Delete")) {
                requestDeleteConversation(summary.id, summary.title);
            }
            ImGui::EndDisabled();
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }

    if (shown == 0) {
        ImGui::TextDisabled(searching ? "No matches." : "No conversations yet.");
    }
}

// ============================================================================
// Popups
// ============================================================================

void AssistantUI::renderClearPopup()
{
    if (m_openClearPopup) {
        ImGui::OpenPopup("Clear conversation?");
        m_openClearPopup = false;
    }
    if (ImGui::BeginPopupModal("Clear conversation?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(
            "All messages in the active conversation will be removed.\n"
            "The conversation itself is kept.");
        ImGui::Separator();
        if (ImGui::Button("Clear", ImVec2(100.0f, 0.0f))) {
            clearConversation();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void AssistantUI::renderDeletePopup()
{
    if (m_openDeletePopup) {
        ImGui::OpenPopup("Delete conversation?");
        m_openDeletePopup = false;
    }
    if (ImGui::BeginPopupModal("Delete conversation?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(("Delete \"" + m_deleteTargetTitle + "\"?").c_str());
        ImGui::TextDisabled("This cannot be undone.");
        ImGui::Separator();
        if (ImGui::Button("Delete", ImVec2(100.0f, 0.0f))) {
            deleteConversation(m_deleteTargetId);
            m_deleteTargetId.clear();
            m_deleteTargetTitle.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

// ============================================================================
// Context control setters (per-request)
// ============================================================================

void AssistantUI::setIncludeProfileInstructions(bool include)
{
    m_includeProfileInstructions = include;
    m_contextPreviewStale = true;
}

void AssistantUI::setIncludePersonalization(bool include)
{
    m_includePersonalization = include;
    m_contextPreviewStale = true;
}

void AssistantUI::setIncludeAttachments(bool include)
{
    m_includeAttachments = include;
    m_contextPreviewStale = true;
}

void AssistantUI::setIncludeConversationHistory(bool include)
{
    m_includeConversationHistory = include;
    m_contextPreviewStale = true;
}

void AssistantUI::setIncludeConversationSummary(bool include)
{
    m_includeConversationSummary = include;
    m_contextPreviewStale = true;
}

} // namespace answered
