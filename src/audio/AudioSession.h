#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "ai/AiTypes.h"
#include "audio/UtteranceSegmenter.h"
#include "audio/WasapiAudioCapture.h"
#include "audio/WhisperTranscriber.h"
#include "core/AsyncJob.h"
#include "interview/InterviewContext.h"

namespace answered {

class AiProfileManager;
class ConversationManager;

namespace ai {
class AiEngine;
class CredentialStore;
}

namespace audio {

struct AudioSettings
{
    bool twoSourceMode{true};
    std::string interviewerDeviceId;
    std::string microphoneDeviceId;
    std::string singleSourceDeviceId;
    bool singleSourceIsInterviewer{true};
    int silenceMs{1800};
    std::string language;         // "", "en", "en-IN", "hi"
    std::string preferredProvider; // "", "groq", "openai"
    bool fallbackEnabled{true};
    bool autoSubmitQuestions{true};
};

struct AudioLogEntry
{
    uint64_t timestampMs{0};
    Speaker speaker{Speaker::System};
    std::string text;
    bool isQuestion{false};
    bool isError{false};
};

// Coordinates the Audio tab:
//   WasapiAudioCapture -> UtteranceSegmenter (per source)
//   -> WhisperTranscriber (background) -> transcript log
//   -> question detection for the interviewer stream -> AiEngine answer.
class AudioSession
{
public:
    AudioSession();
    ~AudioSession();

    AudioSession(const AudioSession&) = delete;
    AudioSession& operator=(const AudioSession&) = delete;

    void initialize(ai::AiEngine* ai, ai::CredentialStore* credentials,
                    ConversationManager* conversations,
                    AiProfileManager* profiles);
    void shutdown();

    bool start(std::string* error);
    void stop(bool flushPending);
    void toggle();
    bool isRecording() const { return m_recording; }

    // Per-frame work: transcription polling, question routing, AI state.
    void update(uint64_t nowMs);

    // AI event routing (shared AiEngine).
    bool handlesRequest(uint64_t id) const;
    void onEngineEvent(const ai::StreamEvent& event);

    const std::vector<AudioLogEntry>& log() const { return m_log; }
    void clearLog();
    float microphoneLevel() const;
    float systemLevel() const;

    AudioSettings& settings() { return m_settings; }
    const AudioSettings& settings() const { return m_settings; }
    void loadSettings();
    void saveSettings();

    std::vector<AudioDeviceInfo> captureDevices();
    std::vector<AudioDeviceInfo> renderDevices();
    std::vector<TranscriptionProviderInfo> providerStatus() const;
    std::string activeProviderName() const;

    const std::string& lastDetectedQuestion() const { return m_lastDetectedQuestion; }
    void answerLastDetectedQuestion();

    const std::string& statusText() const { return m_status; }
    const std::string& lastError() const { return m_error; }
    bool transcriptionBusy() const { return m_transcribing; }

    const std::string& aiAnswerText() const { return m_aiText; }
    bool aiStreaming() const { return m_aiStreaming; }
    const std::string& aiError() const { return m_aiError; }

private:
    struct QueuedUtterance
    {
        Utterance utterance;
        Speaker speaker{Speaker::You};
    };

    void onCapturedAudio(Speaker speaker, const int16_t* samples, size_t count);
    void enqueue(Speaker speaker, std::vector<Utterance>&& utterances);
    bool startNextTranscription();
    void handleTranscriptionResult(const TranscriptionResult& result);
    void routeFinalText(Speaker speaker, const std::string& text, uint64_t timestampMs);
    void submitQuestionToAi(const std::string& question);
    std::string recentFinalTranscript(size_t maxChars) const;
    void appendLog(Speaker speaker, const std::string& text, bool isQuestion,
                   bool isError = false);

    ai::AiEngine* m_ai{nullptr};
    ai::CredentialStore* m_credentials{nullptr};
    ConversationManager* m_conversations{nullptr};
    AiProfileManager* m_profiles{nullptr};

    WasapiAudioCapture m_capture;
    UtteranceSegmenter m_interviewerSegmenter;
    UtteranceSegmenter m_userSegmenter;
    std::shared_ptr<WhisperTranscriber> m_transcriber;

    std::mutex m_queueMutex;
    std::deque<QueuedUtterance> m_utteranceQueue;

    AsyncJob<TranscriptionResult> m_transcriptionJob;
    std::shared_ptr<ai::CancellationToken> m_transcriptionToken;
    bool m_transcribing{false};
    int m_providerStartIndex{0};
    int m_transcriptionAttempts{0};
    QueuedUtterance m_currentUtterance;
    TranscriptionProviderInfo m_currentProvider;

    std::string m_lastSubmittedQuestion;
    std::string m_lastDetectedQuestion;
    std::string m_aiQuestion;

    std::deque<uint64_t> m_aiKnownIds;
    uint64_t m_aiActiveId{0};
    std::string m_aiText;
    std::string m_aiError;
    bool m_aiStreaming{false};

    interview::InterviewProfile m_profile;

    AudioSettings m_settings;
    std::vector<AudioLogEntry> m_log;
    std::string m_status{"Idle"};
    std::string m_error;
    bool m_recording{false};
};

} // namespace audio
} // namespace answered
