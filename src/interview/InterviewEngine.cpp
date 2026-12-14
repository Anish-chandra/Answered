#include "pch.h"
#include "interview/InterviewEngine.h"

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>

#include "ai/AiEngine.h"
#include "core/AiProfileManager.h"
#include "core/AiSettingsResolver.h"
#include "core/ConfigManager.h"
#include "core/ConversationManager.h"
#include "core/Utf8.h"
#include "interview/MoonshineProvider.h"

namespace answered::interview {

namespace {

uint64_t nowMilliseconds()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

std::string trimText(const std::string& value)
{
    const size_t begin = value.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) return {};
    const size_t end = value.find_last_not_of(" \t\r\n");
    return value.substr(begin, end - begin + 1);
}

std::wstring key(const wchar_t* name)
{
    return std::wstring(L"interview.") + name;
}

bool readBool(const wchar_t* name, bool fallback)
{
    return ConfigManager::get().getSetting(key(name), fallback ? L"1" : L"0") == L"1";
}

int readInt(const wchar_t* name, int fallback)
{
    const std::wstring value = ConfigManager::get().getSetting(key(name),
        std::to_wstring(fallback));
    return _wtoi(value.c_str());
}

std::string readString(const wchar_t* name, const std::string& fallback = {})
{
    return answered::to_utf8(
        ConfigManager::get().getSetting(key(name), answered::from_utf8(fallback)));
}

void writeBool(const wchar_t* name, bool value)
{
    ConfigManager::get().setSetting(key(name), value ? L"1" : L"0");
}

void writeInt(const wchar_t* name, int value)
{
    ConfigManager::get().setSetting(key(name), std::to_wstring(value));
}

void writeString(const wchar_t* name, const std::string& value)
{
    ConfigManager::get().setSetting(key(name), answered::from_utf8(value));
}

} // namespace

InterviewEngine::InterviewEngine() = default;

InterviewEngine::~InterviewEngine()
{
    shutdown();
}

void InterviewEngine::initialize(ai::AiEngine* ai, ConversationManager* conversations,
                                 AiProfileManager* profiles, const std::string& appDir)
{
    m_ai = ai;
    m_conversations = conversations;
    m_profiles = profiles;
    m_appDir = appDir;
    loadSettings();
}

void InterviewEngine::shutdown()
{
    stopAudio();
    if (m_state != SessionState::Idle) {
        m_state = SessionState::Idle;
    }
}

// ---------------------------------------------------------------------------
// Settings and profile persistence
// ---------------------------------------------------------------------------

void InterviewEngine::loadSettings()
{
    m_settings.automaticAnswers = readBool(L"auto_answers", false);
    m_settings.silenceMs = readInt(L"silence_ms", 1800);
    m_settings.questionSensitivity = readInt(L"sensitivity", 50);
    m_settings.ttsEnabled = readBool(L"tts", false);
    m_settings.practiceDifficulty = readInt(L"difficulty", 1);
    m_settings.transcriptFontScale =
        static_cast<float>(readInt(L"font_scale_x100", 100)) / 100.0f;
    m_settings.persistSessions = readBool(L"persist", true);
    m_settings.behavioralPractice = readBool(L"behavioral", false);
    m_settings.consentAcknowledged = readBool(L"consent", false);
    m_settings.microphoneDeviceId = readString(L"microphone");
    m_settings.systemAudioDeviceId = readString(L"system_audio");
    m_settings.moonshineModelPath = readString(L"moonshine_model");
    m_settings.moonshinePython = readString(L"moonshine_python", "python");

    m_profile.resume = readString(L"profile.resume");
    m_profile.jobDescription = readString(L"profile.job_description");
    m_profile.targetRole = readString(L"profile.target_role");
    m_profile.company = readString(L"profile.company");
    m_profile.techStack = readString(L"profile.tech_stack");
    m_profile.projects = readString(L"profile.projects");
    m_profile.notes = readString(L"profile.notes");
    clampInterviewProfile(&m_profile);

    QuestionDetectorConfig detector;
    detector.silenceMs = m_settings.silenceMs;
    detector.minLength = static_cast<size_t>(
        std::max(4, 12 - m_settings.questionSensitivity * 10 / 100));
    m_detector.setConfig(detector);
}

void InterviewEngine::saveSettings()
{
    writeBool(L"auto_answers", m_settings.automaticAnswers);
    writeInt(L"silence_ms", m_settings.silenceMs);
    writeInt(L"sensitivity", m_settings.questionSensitivity);
    writeBool(L"tts", m_settings.ttsEnabled);
    writeInt(L"difficulty", m_settings.practiceDifficulty);
    writeInt(L"font_scale_x100",
             static_cast<int>(m_settings.transcriptFontScale * 100.0f));
    writeBool(L"persist", m_settings.persistSessions);
    writeBool(L"behavioral", m_settings.behavioralPractice);
    writeBool(L"consent", m_settings.consentAcknowledged);
    writeString(L"microphone", m_settings.microphoneDeviceId);
    writeString(L"system_audio", m_settings.systemAudioDeviceId);
    writeString(L"moonshine_model", m_settings.moonshineModelPath);
    writeString(L"moonshine_python", m_settings.moonshinePython);

    QuestionDetectorConfig detector;
    detector.silenceMs = m_settings.silenceMs;
    detector.minLength = static_cast<size_t>(
        std::max(4, 12 - m_settings.questionSensitivity * 10 / 100));
    m_detector.setConfig(detector);
}

void InterviewEngine::saveProfile()
{
    clampInterviewProfile(&m_profile);
    writeString(L"profile.resume", m_profile.resume);
    writeString(L"profile.job_description", m_profile.jobDescription);
    writeString(L"profile.target_role", m_profile.targetRole);
    writeString(L"profile.company", m_profile.company);
    writeString(L"profile.tech_stack", m_profile.techStack);
    writeString(L"profile.projects", m_profile.projects);
    writeString(L"profile.notes", m_profile.notes);
}

// ---------------------------------------------------------------------------
// Session lifecycle
// ---------------------------------------------------------------------------

bool InterviewEngine::startSession(InterviewMode mode, std::string* error)
{
    if (m_state == SessionState::Active) {
        return true;
    }
    m_mode = mode;
    m_sessionError.clear();
    m_transcript.clear();
    m_questions.clear();
    m_lastQuestion.clear();
    m_lastInterviewerText.clear();
    m_detector.reset();
    m_answerText.clear();
    m_answerError.clear();
    m_answerStreaming = false;
    m_lastQuestionAnswer.clear();
    m_suggestionHistory.clear();
    m_practiceQuestion.clear();
    m_practiceFeedback.clear();
    m_strengths.clear();
    m_improvements.clear();
    m_sessionStartMs = nowMilliseconds();

    if (mode == InterviewMode::LiveCoaching) {
        if (!m_settings.consentAcknowledged) {
            m_sessionError =
                "Confirm that you have consent to record this interview in "
                "Interview Mode settings before starting live coaching.";
            m_state = SessionState::Error;
            if (error != nullptr) {
                *error = m_sessionError;
            }
            return false;
        }
        std::string audioError;
        if (!startAudio(&audioError)) {
            m_sessionError = audioError;
            m_state = SessionState::Error;
            if (error != nullptr) {
                *error = audioError;
            }
            return false;
        }
    }
    if (m_settings.persistSessions) {
        ensureSessionConversation();
    }
    m_state = SessionState::Active;

    if (mode == InterviewMode::Practice) {
        requestPracticeQuestion();
    }
    return true;
}

void InterviewEngine::pauseSession()
{
    if (m_state != SessionState::Active) {
        return;
    }
    stopAudio();
    m_state = SessionState::Paused;
}

void InterviewEngine::resumeSession()
{
    if (m_state != SessionState::Paused) {
        return;
    }
    if (m_mode == InterviewMode::LiveCoaching) {
        std::string audioError;
        if (!startAudio(&audioError)) {
            m_sessionError = audioError;
            return;
        }
    }
    m_sessionError.clear();
    m_state = SessionState::Active;
}

void InterviewEngine::stopSession()
{
    if (m_state == SessionState::Idle) {
        return;
    }
    // Cancel any in-flight suggestion so late responses are ignored.
    if (m_ai != nullptr && m_activeRequestId != 0) {
        m_ai->cancel(m_activeRequestId);
    }
    m_activeRequestId = 0;
    m_activeRole = RequestRole::None;
    m_answerStreaming = false;
    stopAudio();
    if (m_settings.persistSessions) {
        saveSession();
    }
    m_state = SessionState::Idle;
}

void InterviewEngine::toggleSession()
{
    switch (m_state) {
    case SessionState::Idle:
    case SessionState::Error: {
        std::string error;
        startSession(InterviewMode::LiveCoaching, &error);
        break;
    }
    case SessionState::Active:
        pauseSession();
        break;
    case SessionState::Paused:
        resumeSession();
        break;
    }
}

// ---------------------------------------------------------------------------
// Per-frame update
// ---------------------------------------------------------------------------

void InterviewEngine::update(uint64_t nowMs)
{
    if (m_stt) {
        std::vector<TranscriptChunk> chunks;
        m_stt->poll(&chunks);
        for (const TranscriptChunk& chunk : chunks) {
            const size_t index = m_transcript.addChunk(chunk, nowMs);
            if (chunk.isFinal && index != static_cast<size_t>(-1)) {
                persistLine(speakerPrefix(chunk.speaker), chunk.text);
            }
        }
    }

    if (m_state != SessionState::Active) {
        return;
    }

    // Run detection on the latest interviewer text every frame so the
    // configured silence interval can finalize a question even without new
    // audio arriving.
    const std::string interviewer =
        m_transcript.recentTextForSpeaker(Speaker::Interviewer, 1200);
    if (!interviewer.empty()) {
        std::string question;
        if (m_detector.observe(interviewer, nowMs, &question)) {
            m_questions.push_back(question);
            m_lastQuestion = question;
            m_transcript.markLastQuestion(true);
            persistLine("[Question]", question);
            if (m_settings.automaticAnswers && !m_answerStreaming &&
                m_activeRequestId == 0) {
                requestAnswer(question);
            }
        }
    }
}

void InterviewEngine::clearTranscript()
{
    m_transcript.clear();
    m_questions.clear();
    m_lastQuestion.clear();
    m_detector.reset();
}

// ---------------------------------------------------------------------------
// AI requests
// ---------------------------------------------------------------------------

uint64_t InterviewEngine::submitPrompt(const std::string& prompt, const char* systemPrompt)
{
    if (m_ai == nullptr) {
        m_answerError = "The AI engine is unavailable.";
        return 0;
    }
    if (m_ai->isBusy()) {
        m_answerError = "The AI is busy with another request. Try again when it finishes.";
        return 0;
    }

    std::optional<ai::Conversation> active;
    if (m_conversations) {
        active = m_conversations->activeConversation();
    }
    const EffectiveAiSettings effective = resolveEffectiveAiSettings(
        ConfigManager::get().getSettings(),
        active ? &active.value() : nullptr,
        m_ai->registry(), {}, {});

    ai::Request request;
    request.providerId = effective.providerId;
    request.model = effective.modelId;
    request.systemInstructions = systemPrompt;
    request.messages.push_back(
        ai::ChatMessage{ ai::Role::User, prompt });

    m_answerText.clear();
    m_answerError.clear();
    m_answerStreaming = false;

    const uint64_t id = m_ai->submit(std::move(request));
    if (id == 0) {
        m_answerError = "The AI request was rejected.";
        return 0;
    }
    m_activeRequestId = id;
    m_knownRequestIds.push_back(id);
    while (m_knownRequestIds.size() > 32) {
        m_knownRequestIds.pop_front();
    }
    m_answerStreaming = true;
    return id;
}

uint64_t InterviewEngine::requestAnswer(const std::string& question)
{
    m_answerQuestion = question;
    m_activeRole = RequestRole::Answer;
    return submitPrompt(
        buildAnswerPrompt(m_profile, question, boundedContext(8000)),
        "You are a concise, honest interview coach. Never invent the candidate's experience.");
}

uint64_t InterviewEngine::requestPracticeQuestion()
{
    m_activeRole = RequestRole::Practice;
    return submitPrompt(
        buildPracticeQuestionPrompt(m_profile, m_settings.behavioralPractice,
                                    m_settings.practiceDifficulty, m_practiceQuestion),
        "You are an interviewer. Output exactly one question and nothing else.");
}

uint64_t InterviewEngine::requestEvaluation(const std::string& question,
                                            const std::string& answer)
{
    m_activeRole = RequestRole::Evaluation;
    return submitPrompt(buildEvaluationPrompt(m_profile, question, answer),
                         "You are an interview evaluator. Be specific and brief.");
}

bool InterviewEngine::handlesRequest(uint64_t id) const
{
    return id != 0 &&
        std::find(m_knownRequestIds.begin(), m_knownRequestIds.end(), id) !=
            m_knownRequestIds.end();
}

void InterviewEngine::onEngineEvent(const ai::StreamEvent& event)
{
    const uint64_t id = eventRequestId(event);
    if (!handlesRequest(id)) {
        return;
    }
    // Late events from a cancelled or previous session are consumed without
    // side effects (the Assistant must not fall back to treating them as chat).
    if (m_activeRequestId == 0 || id != m_activeRequestId) {
        return;
    }

    bool terminal = false;
    switch (eventType(event)) {
    case ai::StreamEvent::Type::Started:
        m_answerStreaming = true;
        break;
    case ai::StreamEvent::Type::TextDelta:
        m_answerText += event.delta.delta;
        break;
    case ai::StreamEvent::Type::Completed:
        if (!event.completed.text.empty()) {
            m_answerText = event.completed.text;
        }
        m_answerStreaming = false;
        terminal = true;
        handleCompletedRequest();
        break;
    case ai::StreamEvent::Type::Error:
        m_answerError = event.error.error.userMessage.empty()
            ? event.error.error.detail
            : event.error.error.userMessage;
        m_answerStreaming = false;
        terminal = true;
        break;
    case ai::StreamEvent::Type::Cancelled:
        m_answerStreaming = false;
        terminal = true;
        break;
    }

    if (terminal && m_activeRequestId == id) {
        m_activeRequestId = 0;
    }
}

void InterviewEngine::handleCompletedRequest()
{
    switch (m_activeRole) {
    case RequestRole::Answer:
        m_lastQuestionAnswer = m_answerText;
        if (!m_answerQuestion.empty()) {
            m_suggestionHistory.push_back({ m_answerQuestion, m_answerText });
            while (m_suggestionHistory.size() > 20) {
                m_suggestionHistory.erase(m_suggestionHistory.begin());
            }
        }
        persistLine("[Suggestion]", m_answerText);
        break;
    case RequestRole::Practice: {
        m_practiceQuestion = trimText(m_answerText);
        if (!m_practiceQuestion.empty()) {
            m_transcript.addChunk(
                TranscriptChunk{ Speaker::Interviewer, m_practiceQuestion, true },
                nowMilliseconds());
            persistLine("[Interviewer]", m_practiceQuestion);
        }
        break;
    }
    case RequestRole::Evaluation: {
        m_practiceFeedback = m_answerText;
        persistLine("[Feedback]", m_answerText);
        m_strengths.clear();
        m_improvements.clear();
        std::string line;
        for (char ch : m_answerText) {
            if (ch == '\n') {
                const std::string trimmed = trimText(line);
                if (!trimmed.empty()) {
                    std::string lower = trimmed;
                    std::transform(lower.begin(), lower.end(), lower.begin(),
                        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (lower.find("strength") != std::string::npos) {
                        m_strengths.push_back(trimmed);
                    } else if (lower.find("improve") != std::string::npos ||
                               lower.find("weakness") != std::string::npos) {
                        m_improvements.push_back(trimmed);
                    }
                }
                line.clear();
            } else {
                line.push_back(ch);
            }
        }
        break;
    }
    case RequestRole::None:
        break;
    }
    m_activeRole = RequestRole::None;
}

void InterviewEngine::cancelAnswer()
{
    if (m_ai != nullptr && m_activeRequestId != 0) {
        m_ai->cancel(m_activeRequestId);
    }
    m_answerStreaming = false;
}

void InterviewEngine::submitPracticeAnswer(const std::string& answer)
{
    const std::string trimmed = trimText(answer);
    if (trimmed.empty() || m_practiceQuestion.empty()) {
        return;
    }
    m_transcript.addChunk(TranscriptChunk{ Speaker::You, trimmed, true },
                          nowMilliseconds());
    persistLine("[You]", trimmed);
    requestEvaluation(m_practiceQuestion, trimmed);
}

// ---------------------------------------------------------------------------
// Audio and transcription
// ---------------------------------------------------------------------------

bool InterviewEngine::startAudio(std::string* error)
{
    if (m_audio.isRunning()) {
        return true;
    }

    MoonshineProvider::Config config;
    config.pythonExecutable = m_settings.moonshinePython;
    config.workerScriptPath = m_appDir + "\\tools\\moonshine_worker.py";
    config.modelPath = m_settings.moonshineModelPath;
    m_stt = std::make_unique<MoonshineProvider>(config);

    std::string sttError;
    if (!m_stt->initialize(&sttError)) {
        m_stt.reset();
        if (error != nullptr) {
            *error = sttError;
        }
        return false;
    }

    AudioCaptureConfig audioConfig;
    audioConfig.microphoneDeviceId = m_settings.microphoneDeviceId;
    audioConfig.systemAudioDeviceId = m_settings.systemAudioDeviceId;
    audioConfig.captureMicrophone = true;
    audioConfig.captureSystemAudio = true;

    SpeechToTextProvider* stt = m_stt.get();
    std::string audioError;
    const bool started = m_audio.start(audioConfig,
        [stt](Speaker speaker, const int16_t* samples, size_t count) {
            // Worker thread: the provider is thread-safe and owns no UI state.
            stt->feedAudio(speaker, samples, count);
        },
        &audioError);
    if (!started) {
        m_stt->shutdown();
        m_stt.reset();
        if (error != nullptr) {
            *error = audioError;
        }
        return false;
    }
    return true;
}

void InterviewEngine::stopAudio()
{
    // Join the audio workers before destroying the provider they call into.
    m_audio.stop();
    if (m_stt) {
        m_stt->shutdown();
        m_stt.reset();
    }
}

bool InterviewEngine::audioRunning() const
{
    return m_audio.isRunning();
}

float InterviewEngine::microphoneLevel() const
{
    return m_audio.microphoneLevel();
}

float InterviewEngine::systemLevel() const
{
    return m_audio.systemAudioLevel();
}

SttStatus InterviewEngine::sttStatus() const
{
    if (m_stt) {
        return m_stt->status();
    }
    SttStatus status;
    status.engineId = "none";
    status.engineName = "Transcription inactive";
    status.local = true;
    status.available = false;
    status.message = "Start a live session to enable local transcription.";
    return status;
}

std::vector<AudioDeviceInfo> InterviewEngine::captureDevices()
{
    return AudioCaptureService::listCaptureDevices();
}

std::vector<AudioDeviceInfo> InterviewEngine::renderDevices()
{
    return AudioCaptureService::listRenderDevices();
}

// ---------------------------------------------------------------------------
// Persistence
// ---------------------------------------------------------------------------

void InterviewEngine::ensureSessionConversation()
{
    if (m_conversations == nullptr) {
        return;
    }
    if (!m_sessionConversationId.empty() &&
        m_conversations->find(m_sessionConversationId)) {
        return;
    }
    m_sessionConversationId.clear();

    const std::string modeName =
        m_mode == InterviewMode::Practice ? "Practice" : "Live";
    const std::string title = "Interview: " + modeName + " session";

    std::string newId;
    std::string error;
    const std::string profileId = m_profiles ? m_profiles->activeProfileId() : std::string{};
    const std::string providerId =
        answered::to_utf8(ConfigManager::get().getSettings().m_aiProvider);
    const std::string modelId =
        answered::to_utf8(ConfigManager::get().getSettings().m_aiModel);
    if (m_conversations->createConversation(title, profileId, providerId, modelId,
                                            &newId, &error)) {
        m_conversations->setActiveConversation(newId, &error);
        m_sessionConversationId = newId;
    }
}

void InterviewEngine::persistLine(const std::string& prefix, const std::string& text)
{
    if (!m_settings.persistSessions || m_conversations == nullptr ||
        m_sessionConversationId.empty() || text.empty()) {
        return;
    }
    // System role: kept in the conversation record and export, never sent to
    // the model as chat history.
    const ai::ChatMessage message{ ai::Role::System, prefix + " " + text };
    m_conversations->appendMessage(m_sessionConversationId, message, nullptr);
}

void InterviewEngine::saveSession()
{
    if (m_conversations == nullptr || m_sessionConversationId.empty()) {
        return;
    }
    const uint64_t durationSeconds =
        (nowMilliseconds() - m_sessionStartMs) / 1000u;
    persistLine("[Session]",
        std::string("mode=") + (m_mode == InterviewMode::Practice ? "practice" : "live") +
        " duration_s=" + std::to_string(durationSeconds) +
        " questions=" + std::to_string(m_questions.size()));
}

std::string InterviewEngine::boundedContext(size_t maxChars) const
{
    return m_transcript.recentText(maxChars);
}

} // namespace answered::interview
