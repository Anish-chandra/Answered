#pragma once

#include <windows.h>

#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "core/AttachmentSet.h"
#include "core/ContextBuilder.h"
#include "core/ContextBuildResult.h"
#include "core/BackgroundWindowResolver.h"
#include "core/ScreenCapture.h"
#include "core/ScreenInspection.h"
#include "core/AsyncJob.h"
#include "ai/AiTypes.h"
#include "ai/AiProvider.h"
#include "browser/WebViewManager.h"
#include "ui/CaptureFlowState.h"
#include "ui/CaptureOverlay.h"

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

namespace answered {

namespace interview {
class InterviewUI;
}
namespace audio {
class AudioTab;
}

// Forward-declared enum class for assistant UI state.
enum class UiState : int {
    Idle,
    Preparing,
    Generating,
    Completed,
    Error,
    Cancelled
};

// Message type alias for assistant UI message history.
using Message = ai::ChatMessage;

namespace ai {
class AiEngine;
class OllamaProvider;
}

class AiProfileManager;
class ConversationManager;

// Floating Assistant window.
//
// The Assistant owns only UI state (search fields, rename/delete drafts, the
// composer, the in-flight request and the AI configuration drafts).
// Conversations and message history live in the application-owned
// ConversationManager; provider access goes through the shared AiEngine.
// All methods run on the UI thread: the engine worker never touches this
// object or the conversation manager, it only enqueues stream events that are
// drained here with AiEngine::pollEvents().
class AssistantUI
{
public:
    AssistantUI();
    ~AssistantUI();

    // Primary sections of the floating Assistant.
    enum class Section { Ask, Browser, Interview, Audio };

    // Renders the floating Assistant into the current ImGui context.
    void render(HWND hwnd);

    void setActiveSection(Section section);
    Section activeSection() const { return m_activeSection; }

    // Hotkey entry points (routed from HotkeyManager by Application).
    void triggerSnipFromHotkey();
    void triggerInspectFromHotkey();
    void startNewConversation();
    void requestStopGeneration();
    void toggleInterviewSession();
    void answerLastQuestion();
    // Hotkey Ctrl+Shift+L: start/stop Audio-tab listening.
    void toggleAudioListening();

    void setEngine(ai::AiEngine* engine);
    void setOllamaProvider(ai::OllamaProvider* provider);
    void setProfileManager(AiProfileManager* profiles);
    void setConversationManager(ConversationManager* conversations);

    // Restores and focuses the main Dashboard window. Wired by Application so
    // the Assistant never creates a second Dashboard.
    void setOpenDashboardCallback(std::function<void()> callback);

    // D3D11 device used to build the capture preview texture (owned by the
    // renderer; the Assistant only creates its own shader resource view).
    void setD3DDevice(ID3D11Device* device, ID3D11DeviceContext* context);

    // The ImGui context this Assistant renders into. render() refuses to run
    // when another context is current, which protects against context leaks
    // from synchronous message dispatch.
    void setImGuiContext(ImGuiContext* context);

    void onFileDropped(const char* path, int x, int y);

    // Context control toggles per-request.
    // Each toggle affects the ContextBuildResult for the upcoming send;
    // the current user prompt is always included regardless of these settings.
    void setIncludeProfileInstructions(bool include);
    void setIncludePersonalization(bool include);
    void setIncludeAttachments(bool include);
    void setIncludeConversationHistory(bool include);
    void setIncludeConversationSummary(bool include);

    // Context Preview.
    void renderContextPreview();
    void buildContextPreview();

    // Attachment helpers
    void renderAttachments();
    void renderAttachButton();
    void addAttachment(const std::string& path);
    void removeAttachment(size_t index);
    void clearAttachments();
    std::string attachmentContext() const;

    // AI configuration (reuses ConfigManager, AiProfileManager, CredentialStore)
    void saveProviderSelection(const std::string& providerId);
    void saveModelSelection(const std::string& modelId);
    void saveProfileSelection(const std::string& profileId);
    bool providerRequiresApiKey(const std::string& providerId) const;
    bool providerHasApiKey(const std::string& providerId) const;

    // Engine integration (UI thread only)
    void pollEngineEvents();
    void sendUserMessage();
    void cancelRequest();
    void finishRequest();
    void persistAssistantMessage(const std::string& conversationId,
                                 const std::string& text);
    void persistSystemNotice(const std::string& conversationId,
                             const std::string& text);

    // Phase 9E request actions.
    void regenerateLast();
    void continueLast();
    void retryLast();

    // Actions
    void clearConversation();
    void copyConversation();
    void exportActiveConversation();
    void exportConversation(const std::string& conversationId);
    void copyToClipboard(const std::string& text);
    void showToast(std::string text);

    // State helpers
    void setState(UiState state);
    const char* stateLabel() const;
    ImVec4 stateColor() const;

    // Context helpers
    std::string activeProfileName() const;
    std::string configuredProviderId() const;
    std::string configuredModelId() const;
    void loadMicrophones();

    ai::AiEngine* m_engine{nullptr};
    ai::OllamaProvider* m_ollama{nullptr};
    AiProfileManager* m_profiles{nullptr};
    ConversationManager* m_conversations{nullptr};
    HWND m_hwnd{nullptr};

    // Active section and WebView2 browser hosted in the Assistant.
    Section m_activeSection{Section::Ask};
    // Set when the section is changed programmatically (hotkey) so the tab bar
    // is synchronized instead of overriding the request on the next frame.
    bool m_sectionSelectionRequested{false};
    int m_lastRenderedSection{-1};
    WebViewManager m_browser;
    bool m_browserInitialized{false};
    char m_browserAddress[1024]{};
    std::string m_browserError;
    std::wstring m_pendingNavigation;
    bool m_browserHostVisible{false};
    bool m_browserBoundsValid{false};
    RECT m_browserBounds{0, 0, 0, 0};

    // Interview Mode workspace (owned; created lazily).
    std::unique_ptr<interview::InterviewUI> m_interviewUI;

    // Audio tab workspace (owned; created lazily).
    std::unique_ptr<audio::AudioTab> m_audioTab;

    // Displayed conversation (snapshot of the manager's active conversation,
    // refreshed on change instead of copied every frame).
    std::string m_activeConversationId;
    std::vector<Message> m_displayMessages;

    // In-flight request. m_requestConversationId records which conversation
    // started it so late events can never update another conversation.
    uint64_t m_requestId{0};
    std::string m_requestConversationId;
    std::string m_streamingText;
    bool m_cancelRequested{false};

    // Sidebar state
    bool m_showSidebar{true};
    float m_sidebarWidth{170.0f};
    std::string m_search;
    std::string m_lastSearch;
    bool m_searchContent{false};
    std::vector<std::string> m_searchResults;
    bool m_showArchived{false};
    std::string m_renameId;
    std::string m_renameBuffer;
    std::string m_deleteTargetId;
    std::string m_deleteTargetTitle;
    bool m_openDeletePopup{false};
    bool m_focusRename{false};
    bool m_focusComposer{false};

    // AI configuration popup drafts (never persisted; the key buffer is
    // cleared after use and never logged or shown).
    bool m_customModelMode{false};
    bool m_openAiConfigPopup{false};
    std::string m_customModelBuffer;
    std::string m_keyInput;
    std::string m_configError;

    // Capture / inspection state.
    bool m_captureOverlayActive{false}; // region overlay running
    bool m_captureInspectMode{false};   // picker target: inspect instead of capture
    bool m_openWindowPicker{false};
    std::vector<ExternalWindowInfo> m_captureWindows;
    CaptureFlowState m_captureFlow;

    // A capture or inspection result waiting for Confirm / Retake / Cancel.
    // Holds the binary payload in memory; no temporary file is involved.
    enum class PendingKind { None, Image, Inspection };
    struct PendingCapture {
        PendingKind kind{PendingKind::None};
        std::vector<unsigned char> bgra;
        std::vector<unsigned char> png;
        int width{0};
        int height{0};
        std::string inspectionText;
        int inspectionNodes{0};
        bool inspectionTruncated{false};
        std::string sourceApplication;
        std::string sourceTitle;
        HWND sourceWindow{nullptr};
        bool sourceIsRegion{false};
        uint64_t timestampMs{0};
    };
    PendingCapture m_pendingCapture;

    // Background capture/inspection. A hung cross-process call is abandoned
    // at shutdown instead of blocking the UI thread.
    AsyncJob<CaptureResult> m_captureJob;
    AsyncJob<InspectionResult> m_inspectionJob;

    // Capture preview texture (DirectX 11 SRV owned by this object).
    ID3D11Device* m_d3dDevice{nullptr};
    ID3D11DeviceContext* m_d3dContext{nullptr};
    ID3D11ShaderResourceView* m_previewTexture{nullptr};
    int m_previewTexWidth{0};
    int m_previewTexHeight{0};

    // Dashboard restore callback (set by Application).
    std::function<void()> m_openDashboard;

    // Expected ImGui context (set by Application).
    ImGuiContext* m_imGuiContext{nullptr};

    // Asynchronous provider connection test. Only started by an explicit
    // "Test connection" click; never during startup or tests.
    std::future<ai::ConnectionTestResult> m_connectionFuture;
    std::string m_connectionResult;
    bool m_connectionResultSuccess{false};

    // Attachment file picker buffer.
    std::string m_attachPathBuffer;

    // Composer / status
    std::string m_input;
    std::string m_errorText;
    std::string m_toast;
    double m_toastUntil{0.0};

    UiState m_state{UiState::Idle};
    bool m_scrollToBottom{false};

    // Copy handler reused for Markdown code blocks (avoids a per-frame
    // std::function allocation for every rendered message).
    std::function<void(const std::string&)> m_markdownCopyHandler;

    // Background Markdown export (the file write never blocks the UI thread).
    struct ExportResult {
        bool ok{false};
        std::string path;
        std::string error;
    };
    std::future<ExportResult> m_exportFuture;
    // Pending export target, consumed when the background write finishes.
    std::string m_exportPathBuffer;

    // Header state
    bool m_showNewConversationButton{false};
    bool m_openClearPopup{false};
    std::vector<std::string> m_microphoneNames;
    bool m_microphonesLoaded{false};

    // Attachment management.
    AttachmentSet m_attachments;
    std::string m_attachError;
    bool m_openAttachPopup{false};
    std::string m_attachPathToRemove;

    // Context control toggles.
    bool m_includeProfileInstructions{true};
    bool m_includePersonalization{true};
    bool m_includeAttachments{true};
    bool m_includeConversationHistory{true};
    bool m_includeConversationSummary{true};

    // Context Preview state.
    bool m_openContextPreview{false};
    ContextBuildResult m_lastContextResult;
    bool m_contextPreviewStale{true};

    // Generation settings (Phase 9E). Zero/absent values fall back to the
    // provider defaults.
    float m_temperature{0.5f};
    bool m_temperatureEnabled{false};
    int m_maxTokens{0};

    // Last submitted request snapshot for Regenerate/Continue/Retry.
    ai::Request m_lastRequest;
    bool m_hasLastRequest{false};

private:
    // Rendering helpers.
    void renderHeader();
    void renderSectionNav();
    void renderBrowserSection();
    audio::AudioTab* ensureAudioTab();    void updateBrowserHost();
    void ensureBrowserInitialized();
    void retryBrowserInitialization();
    void renderWindowMenu();
    void renderAiConfigPopup();
    void renderAskTab();
    void renderStatusBanner();
    void renderConversation(float height);
    void renderComposer();
    void renderPendingPreview();
    void renderWindowPicker();
    void pollCaptureJobs();
    void startWindowCapture(const ExternalWindowInfo& window);
    void startWindowInspection(const ExternalWindowInfo& window);
    void startFullScreenCapture();
    void startRegionCapture();
    void confirmPendingCapture();
    void cancelPendingCapture();
    void retakePendingCapture();
    void openWindowPicker(bool forInspection);
    void ensurePreviewTexture();
    void releasePreviewTexture();
    void pollConnectionTest();
    void renderSidebar(float height);
    void renderConversationList();
    void renderClearPopup();
    void renderDeletePopup();
    void renderContextControls();
    void renderGenerationSettings();

    // Conversation helpers.
    void refreshActiveConversation();
    void createConversation();
    void setActiveConversation(const std::string& id);
    void requestDeleteConversation(const std::string& id, const std::string& title);
    void deleteConversation(const std::string& id);

    // Request submission shared by send/regenerate/continue/retry.
    void submitRequest(ai::Request request);

    // Phase 9E-Fix (F4): single source of truth for the context that is both
    // previewed and sent. prepareContext() runs the ContextBuilder budget
    // plan once; the preview renders it and the request transmits exactly
    // its fields.
    struct PreparedContext {
        std::string systemInstructions;
        std::string userContext;
        ContextPlan plan;
    };
    PreparedContext prepareContext() const;
    uint64_t contextFingerprint() const;

    PreparedContext m_lastPrepared;
    uint64_t m_contextFingerprint{0};
};

} // namespace answered