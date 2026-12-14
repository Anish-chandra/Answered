#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ai/AiTypes.h"
#include "interview/AudioCaptureService.h"
#include "interview/InterviewContext.h"
#include "interview/InterviewTypes.h"
#include "interview/QuestionDetector.h"
#include "interview/SpeechToTextProvider.h"
#include "interview/TranscriptManager.h"

namespace answered {

class AiProfileManager;
class ConversationManager;

namespace ai {
class AiEngine;
}

namespace interview {

enum class InterviewMode
{
    Practice,
    LiveCoaching
};

enum class SessionState
{
    Idle,
    Active,
    Paused,
    Error
};

struct InterviewSettings
{
    bool automaticAnswers{false};
    int silenceMs{1800};
    int questionSensitivity{50};
    bool ttsEnabled{false};
    int practiceDifficulty{1};
    float transcriptFontScale{1.0f};
    bool persistSessions{true};
    bool behavioralPractice{false};
    // Explicit user acknowledgement before any live interview recording.
    bool consentAcknowledged{false};
    std::string microphoneDeviceId;
    std::string systemAudioDeviceId;
    std::string moonshineModelPath;
    std::string moonshinePython{"python"};
};

// Coordinates one interview workspace:
//   AudioCaptureService -> SpeechToTextProvider -> TranscriptManager
//   -> QuestionDetector -> AI answer generation (via the shared AiEngine)
//   -> session persistence (via the shared ConversationManager).
//
// The UI polls update() once per frame; audio and AI work never touch ImGui.
class InterviewEngine
{
public:
    InterviewEngine();
    ~InterviewEngine();

    InterviewEngine(const InterviewEngine&) = delete;
    InterviewEngine& operator=(const InterviewEngine&) = delete;

    void initialize(ai::AiEngine* ai, ConversationManager* conversations,
                    AiProfileManager* profiles, const std::string& appDir);
    void shutdown();

    // --- session lifecycle -------------------------------------------------
    bool startSession(InterviewMode mode, std::string* error);
    void pauseSession();
    void resumeSession();
    void stopSession();
    void toggleSession();
    SessionState state() const { return m_state; }
    InterviewMode mode() const { return m_mode; }
    const std::string& sessionError() const { return m_sessionError; }
    uint64_t sessionStartedMs() const { return m_sessionStartMs; }

    // --- per-frame UI update ----------------------------------------------
    void update(uint64_t nowMs);

    // --- transcript --------------------------------------------------------
    const TranscriptManager& transcript() const { return m_transcript; }
    void clearTranscript();
    std::vector<std::string> questions() const { return m_questions; }
    const std::string& lastQuestion() const { return m_lastQuestion; }

    // --- AI request routing ------------------------------------------------
    uint64_t requestAnswer(const std::string& question);
    uint64_t requestPracticeQuestion();
    uint64_t requestEvaluation(const std::string& question, const std::string& answer);
    bool handlesRequest(uint64_t id) const;
    void onEngineEvent(const ai::StreamEvent& event);
    bool answerStreaming() const { return m_answerStreaming; }
    const std::string& answerText() const { return m_answerText; }
    const std::string& answerError() const { return m_answerError; }
    void cancelAnswer();
    std::string lastQuestionAnswer() const { return m_lastQuestionAnswer; }
    // Previous question/answer pairs from this session (bounded).
    const std::vector<std::pair<std::string, std::string>>& suggestionHistory() const
    {
        return m_suggestionHistory;
    }

    // --- practice ----------------------------------------------------------
    const std::string& practiceQuestion() const { return m_practiceQuestion; }
    const std::string& practiceFeedback() const { return m_practiceFeedback; }
    std::vector<std::string> practiceStrengths() const { return m_strengths; }
    std::vector<std::string> practiceImprovements() const { return m_improvements; }
    void submitPracticeAnswer(const std::string& answer);

    // --- context and settings ---------------------------------------------
    InterviewProfile& profile() { return m_profile; }
    InterviewSettings& settings() { return m_settings; }
    void saveProfile();
    void saveSettings();
    void loadSettings();

    // --- audio / transcription --------------------------------------------
    bool startAudio(std::string* error);
    void stopAudio();
    bool audioRunning() const;
    float microphoneLevel() const;
    float systemLevel() const;
    SttStatus sttStatus() const;
    std::vector<AudioDeviceInfo> captureDevices();
    std::vector<AudioDeviceInfo> renderDevices();

    // --- persistence -------------------------------------------------------
    void saveSession();
    const std::string& sessionConversationId() const { return m_sessionConversationId; }

    // Bounded AI context (recent transcript + profile), exposed for the UI.
    std::string boundedContext(size_t maxChars) const;

private:
    void ensureSessionConversation();
    void persistLine(const std::string& prefix, const std::string& text);
    void handleCompletedRequest();
    uint64_t submitPrompt(const std::string& prompt, const char* systemPrompt);
    std::string resolveProviderId() const;
    std::string resolveModelId() const;

    ai::AiEngine* m_ai{nullptr};
    ConversationManager* m_conversations{nullptr};
    AiProfileManager* m_profiles{nullptr};
    std::string m_appDir;

    InterviewSettings m_settings;
    InterviewProfile m_profile;

    TranscriptManager m_transcript{2000};
    QuestionDetector m_detector;
    AudioCaptureService m_audio;
    std::unique_ptr<SpeechToTextProvider> m_stt;

    SessionState m_state{SessionState::Idle};
    InterviewMode m_mode{InterviewMode::LiveCoaching};
    uint64_t m_sessionStartMs{0};
    std::string m_sessionError;
    std::string m_sessionConversationId;

    std::vector<std::string> m_questions;
    std::string m_lastQuestion;
    std::string m_lastInterviewerText;

    enum class RequestRole { None, Answer, Practice, Evaluation };
    uint64_t m_activeRequestId{0};
    RequestRole m_activeRole{RequestRole::None};
    std::deque<uint64_t> m_knownRequestIds;
    std::string m_answerText;
    std::string m_answerError;
    std::string m_answerQuestion;
    std::string m_lastQuestionAnswer;
    std::vector<std::pair<std::string, std::string>> m_suggestionHistory;
    bool m_answerStreaming{false};

    std::string m_practiceQuestion;
    std::string m_practiceFeedback;
    std::vector<std::string> m_strengths;
    std::vector<std::string> m_improvements;
};

} // namespace interview
} // namespace answered
