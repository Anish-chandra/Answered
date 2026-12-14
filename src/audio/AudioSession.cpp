#include "pch.h"
#include "audio/AudioSession.h"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "ai/AiCredentials.h"
#include "ai/AiEngine.h"
#include "audio/RoutingRules.h"
#include "core/AiProfileManager.h"
#include "core/AiSettingsResolver.h"
#include "core/ConfigManager.h"
#include "core/ContextBudget.h"
#include "core/ContextBuilder.h"
#include "core/ConversationManager.h"
#include "core/Utf8.h"
#include "interview/QuestionDetector.h"

namespace answered::audio {

namespace {

uint64_t nowMilliseconds()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

std::wstring settingKey(const wchar_t* name)
{
    return std::wstring(L"audio.") + name;
}

bool readBool(const wchar_t* name, bool fallback)
{
    return ConfigManager::get().getSetting(settingKey(name), fallback ? L"1" : L"0") == L"1";
}

int readInt(const wchar_t* name, int fallback)
{
    const std::wstring value =
        ConfigManager::get().getSetting(settingKey(name), std::to_wstring(fallback));
    return _wtoi(value.c_str());
}

std::string readString(const wchar_t* name, const std::string& fallback = {})
{
    return answered::to_utf8(ConfigManager::get().getSetting(
        settingKey(name), answered::from_utf8(fallback)));
}

void writeBool(const wchar_t* name, bool value)
{
    ConfigManager::get().setSetting(settingKey(name), value ? L"1" : L"0");
}

void writeInt(const wchar_t* name, int value)
{
    ConfigManager::get().setSetting(settingKey(name), std::to_wstring(value));
}

void writeString(const wchar_t* name, const std::string& value)
{
    ConfigManager::get().setSetting(settingKey(name), answered::from_utf8(value));
}

std::string readConfigString(const wchar_t* fullKey)
{
    return answered::to_utf8(ConfigManager::get().getSetting(fullKey, L""));
}

} // namespace

AudioSession::AudioSession() = default;

AudioSession::~AudioSession()
{
    shutdown();
}

void AudioSession::initialize(ai::AiEngine* ai, ai::CredentialStore* credentials,
                              ConversationManager* conversations,
                              AiProfileManager* profiles)
{
    m_ai = ai;
    m_credentials = credentials;
    m_conversations = conversations;
    m_profiles = profiles;
    m_transcriber = std::make_shared<WhisperTranscriber>(credentials);
    loadSettings();

    m_profile.resume = readConfigString(L"interview.profile.resume");
    m_profile.targetRole = readConfigString(L"interview.profile.target_role");
    m_profile.company = readConfigString(L"interview.profile.company");
    m_profile.techStack = readConfigString(L"interview.profile.tech_stack");
    m_profile.projects = readConfigString(L"interview.profile.projects");
    m_profile.jobDescription = readConfigString(L"interview.profile.job_description");
    m_profile.notes = readConfigString(L"interview.profile.notes");
    interview::clampInterviewProfile(&m_profile);
}

void AudioSession::shutdown()
{
    stop(false);
    m_transcriber.reset();
    m_credentials = nullptr;
    m_ai = nullptr;
    m_conversations = nullptr;
    m_profiles = nullptr;
}

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------

void AudioSession::loadSettings()
{
    m_settings.twoSourceMode = readBool(L"two_source", true);
    m_settings.interviewerDeviceId = readString(L"interviewer_device");
    m_settings.microphoneDeviceId = readString(L"microphone_device");
    m_settings.singleSourceDeviceId = readString(L"single_source_device");
    m_settings.singleSourceIsInterviewer = readBool(L"single_source_interviewer", true);
    m_settings.silenceMs = readInt(L"silence_ms", 1800);
    m_settings.language = readString(L"language");
    m_settings.preferredProvider = readString(L"preferred_provider");
    m_settings.fallbackEnabled = readBool(L"fallback", true);
    m_settings.autoSubmitQuestions = readBool(L"auto_submit", true);
}

void AudioSession::saveSettings()
{
    writeBool(L"two_source", m_settings.twoSourceMode);
    writeString(L"interviewer_device", m_settings.interviewerDeviceId);
    writeString(L"microphone_device", m_settings.microphoneDeviceId);
    writeString(L"single_source_device", m_settings.singleSourceDeviceId);
    writeBool(L"single_source_interviewer", m_settings.singleSourceIsInterviewer);
    writeInt(L"silence_ms", m_settings.silenceMs);
    writeString(L"language", m_settings.language);
    writeString(L"preferred_provider", m_settings.preferredProvider);
    writeBool(L"fallback", m_settings.fallbackEnabled);
    writeBool(L"auto_submit", m_settings.autoSubmitQuestions);
}

// ---------------------------------------------------------------------------
// Capture lifecycle
// ---------------------------------------------------------------------------

bool AudioSession::start(std::string* error)
{
    if (m_recording) {
        return true;
    }
    m_error.clear();

    AudioCaptureConfig config;
    if (m_settings.twoSourceMode) {
        config.captureMicrophone = true;
        config.captureSystemAudio = true;
        config.microphoneDeviceId = m_settings.microphoneDeviceId;
        config.systemAudioDeviceId = m_settings.interviewerDeviceId;
    } else if (m_settings.singleSourceIsInterviewer) {
        config.captureMicrophone = false;
        config.captureSystemAudio = true;
        config.systemAudioDeviceId = m_settings.singleSourceDeviceId;
    } else {
        config.captureMicrophone = true;
        config.captureSystemAudio = false;
        config.microphoneDeviceId = m_settings.singleSourceDeviceId;
    }

    SegmentationConfig segmentation;
    segmentation.silenceMs = m_settings.silenceMs;
    m_interviewerSegmenter.configure(segmentation);
    m_userSegmenter.configure(segmentation);
    m_interviewerSegmenter.discard();
    m_userSegmenter.discard();
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        m_utteranceQueue.clear();
    }
    m_providerStartIndex = 0;
    m_lastSubmittedQuestion.clear();

    const bool started = m_capture.start(config,
        [this](Speaker speaker, const int16_t* samples, size_t count) {
            onCapturedAudio(speaker, samples, count);
        }, error);
    if (!started) {
        m_recording = false;
        m_status = "Could not start audio capture";
        return false;
    }
    m_recording = true;
    m_status = "Listening...";
    return true;
}

void AudioSession::stop(bool flushPending)
{
    if (!m_recording) {
        return;
    }
    // Joins the audio threads before touching the segmenters or the
    // transcription client they feed.
    m_capture.stop();

    if (flushPending) {
        std::vector<Utterance> interviewer;
        std::vector<Utterance> user;
        m_interviewerSegmenter.flush(&interviewer);
        m_userSegmenter.flush(&user);
        enqueue(Speaker::Interviewer, std::move(interviewer));
        enqueue(Speaker::You, std::move(user));
    } else {
        m_interviewerSegmenter.discard();
        m_userSegmenter.discard();
    }

    if (m_transcriptionToken) {
        m_transcriptionToken->cancel();
    }
    m_transcriptionJob.abandon();
    m_transcribing = false;

    if (m_ai != nullptr && m_aiActiveId != 0) {
        m_ai->cancel(m_aiActiveId);
    }
    m_aiActiveId = 0;
    m_aiStreaming = false;

    m_recording = false;
    m_status = "Stopped";
    saveSettings();
}

void AudioSession::toggle()
{
    if (m_recording) {
        stop(true);
    } else {
        std::string error;
        if (!start(&error)) {
            m_error = error;
        }
    }
}

void AudioSession::onCapturedAudio(Speaker speaker, const int16_t* samples, size_t count)
{
    if (samples == nullptr || count == 0) {
        return;
    }
    std::vector<Utterance> utterances;
    const uint64_t timestamp = nowMilliseconds();
    if (speaker == Speaker::Interviewer) {
        m_interviewerSegmenter.feed(samples, count, timestamp, &utterances);
    } else {
        m_userSegmenter.feed(samples, count, timestamp, &utterances);
    }
    enqueue(speaker, std::move(utterances));
}

void AudioSession::enqueue(Speaker speaker, std::vector<Utterance>&& utterances)
{
    if (utterances.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_queueMutex);
    for (Utterance& utterance : utterances) {
        m_utteranceQueue.push_back(QueuedUtterance{ std::move(utterance), speaker });
    }
}

// ---------------------------------------------------------------------------
// Transcription
// ---------------------------------------------------------------------------

bool AudioSession::startNextTranscription()
{
    if (m_transcribing || m_transcriber == nullptr) {
        return false;
    }

    QueuedUtterance next;
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        if (m_utteranceQueue.empty()) {
            return false;
        }
        next = std::move(m_utteranceQueue.front());
        m_utteranceQueue.pop_front();
    }

    const std::vector<TranscriptionProviderInfo> providers = providerStatus();
    const int index = selectTranscriptionProvider(providers, m_providerStartIndex);
    if (index < 0) {
        appendLog(Speaker::System,
                  "No transcription provider is configured. Add a Groq or OpenAI API key.",
                  false, true);
        m_status = "Transcription unavailable";
        return false;
    }
    m_currentProvider = providers[static_cast<size_t>(index)];
    const std::string apiKey = m_credentials != nullptr
        ? m_credentials->load(m_currentProvider.id)
        : std::string{};
    if (apiKey.empty()) {
        appendLog(Speaker::System,
                  "No API key is stored for " + m_currentProvider.name + ".",
                  false, true);
        return false;
    }

    TranscriptionRequest request;
    request.pcm = next.utterance.samples;
    request.sampleRate = 16000;
    request.language = m_settings.language;

    auto token = std::make_shared<ai::CancellationToken>();
    m_transcriptionToken = token;
    m_currentUtterance = std::move(next);
    m_transcriptionAttempts = 0;
    m_transcribing = true;
    m_status = std::string("Transcribing ") +
        (m_currentUtterance.speaker == Speaker::Interviewer ? "interviewer" : "microphone") + "...";

    std::shared_ptr<WhisperTranscriber> transcriber = m_transcriber;
    const TranscriptionProviderInfo provider = m_currentProvider;
    m_transcriptionJob.start([transcriber, provider, apiKey, request, token]() mutable {
        TranscriptionResult result =
            transcriber->transcribeWith(provider, apiKey, request, *token);
        if (!apiKey.empty()) {
            SecureZeroMemory(const_cast<char*>(apiKey.data()), apiKey.size());
        }
        return result;
    });
    return true;
}

void AudioSession::handleTranscriptionResult(const TranscriptionResult& result)
{
    m_status = m_recording ? "Listening..." : "Stopped";

    if (result.ok) {
        if (!result.text.empty()) {
            routeFinalText(m_currentUtterance.speaker, result.text, nowMilliseconds());
        }
        m_providerStartIndex = 0;
        return;
    }

    if (result.authFailure) {
        // Never hide a bad key behind a silent fallback.
        appendLog(Speaker::System, m_currentProvider.name + ": " + result.error,
                  false, true);
        m_error = result.error;
        return;
    }
    if (result.retryable && m_settings.fallbackEnabled && m_transcriptionAttempts < 2) {
        ++m_transcriptionAttempts;
        ++m_providerStartIndex;
        {
            std::lock_guard<std::mutex> lock(m_queueMutex);
            m_utteranceQueue.push_front(m_currentUtterance);
        }
        m_status = "Retrying with the next provider...";
        return;
    }
    appendLog(Speaker::System, "Transcription failed: " + result.error, false, true);
    m_error = result.error;
}

void AudioSession::routeFinalText(Speaker speaker, const std::string& text,
                                  uint64_t timestampMs)
{
    appendLog(speaker, text, false);

    const bool interviewerRole = routing::isInterviewerRole(
        m_settings.twoSourceMode, m_settings.singleSourceIsInterviewer, speaker);
    if (!interviewerRole) {
        // The user's own voice is logged but never becomes an AI question.
        return;
    }

    std::string question;
    if (!routing::shouldSubmitQuestion(interviewerRole, text,
                                       m_lastSubmittedQuestion, &question)) {
        return; // no question, or duplicate
    }
    m_lastSubmittedQuestion = interview::QuestionDetector::normalize(question);
    m_lastDetectedQuestion = question;
    if (!m_log.empty()) {
        m_log.back().isQuestion = true;
    }
    if (m_settings.autoSubmitQuestions) {
        submitQuestionToAi(question);
    } else {
        m_status = "Question detected - press Answer last question.";
    }
}

void AudioSession::submitQuestionToAi(const std::string& question)
{
    if (m_ai == nullptr) {
        m_aiError = "The AI engine is unavailable.";
        return;
    }
    if (m_ai->isBusy()) {
        m_aiError = "The AI is busy; the question was not submitted.";
        return;
    }

    std::optional<ai::Conversation> active;
    if (m_conversations) {
        active = m_conversations->activeConversation();
    }
    const EffectiveAiSettings effective = resolveEffectiveAiSettings(
        ConfigManager::get().getSettings(),
        active ? &active.value() : nullptr,
        m_ai->registry(), {}, {});

    interview::InterviewContextLimits limits;
    const std::string systemPrompt =
        "You are a concise interview coach. Use only the candidate context "
        "provided; never invent experience, projects or achievements.";
    const std::string prompt = interview::buildAnswerPrompt(
        m_profile, question, recentFinalTranscript(limits.maxRecentTranscriptChars),
        limits);

    // Reuse the shared context builder so personalization is budgeted exactly
    // like the rest of the application.
    std::string personalization;
    if (ConfigManager::get().getPersonalizationEnabled()) {
        personalization =
            answered::to_utf8(ConfigManager::get().personalizationContextText());
    }
    ContextBudget budget;
    budget.setMaxInput(8192);
    budget.setMaxOutput(4096);
    const ContextPlan plan = ContextBuilder::plan(
        systemPrompt, prompt, "", personalization, 0, "", budget);

    ai::Request request;
    request.providerId = effective.providerId;
    request.model = effective.modelId;
    request.systemInstructions = plan.systemInstructions;
    request.messages.push_back(ai::ChatMessage{ ai::Role::User, plan.userPrompt });
    if (plan.personalizationIncluded) {
        request.userContext = "\nPERSONALIZATION_START\n" +
            plan.personalization + "\nPERSONALIZATION_END";
    }

    m_aiText.clear();
    m_aiError.clear();
    m_aiStreaming = false;
    m_aiQuestion = question;

    const uint64_t id = m_ai->submit(std::move(request));
    if (id == 0) {
        m_aiError = "The AI request was rejected.";
        return;
    }
    m_aiActiveId = id;
    m_aiKnownIds.push_back(id);
    while (m_aiKnownIds.size() > 32) {
        m_aiKnownIds.pop_front();
    }
    m_aiStreaming = true;
    m_status = "Generating answer...";
}

bool AudioSession::handlesRequest(uint64_t id) const
{
    return id != 0 && std::find(m_aiKnownIds.begin(), m_aiKnownIds.end(), id) !=
        m_aiKnownIds.end();
}

void AudioSession::onEngineEvent(const ai::StreamEvent& event)
{
    const uint64_t id = eventRequestId(event);
    if (!handlesRequest(id)) {
        return;
    }
    if (m_aiActiveId == 0 || id != m_aiActiveId) {
        return; // late response from a cancelled or previous session
    }

    switch (eventType(event)) {
    case ai::StreamEvent::Type::Started:
        m_aiStreaming = true;
        break;
    case ai::StreamEvent::Type::TextDelta:
        m_aiText += event.delta.delta;
        break;
    case ai::StreamEvent::Type::Completed: {
        if (!event.completed.text.empty()) {
            m_aiText = event.completed.text;
        }
        m_aiStreaming = false;
        m_aiActiveId = 0;
        if (!m_aiText.empty()) {
            appendLog(Speaker::System, "AI: " + m_aiText, false);
            if (m_conversations) {
                const std::string conversationId = m_conversations->activeConversationId();
                std::string persistError;
                m_conversations->appendMessage(conversationId,
                    ai::ChatMessage{ ai::Role::System,
                                     "[Interviewer] " + m_aiQuestion }, &persistError);
                m_conversations->appendMessage(conversationId,
                    ai::ChatMessage{ ai::Role::Assistant, m_aiText }, &persistError);
            }
        }
        m_status = m_recording ? "Listening..." : "Stopped";
        break;
    }
    case ai::StreamEvent::Type::Error:
        m_aiError = event.error.error.userMessage.empty()
            ? event.error.error.detail
            : event.error.error.userMessage;
        m_aiStreaming = false;
        m_aiActiveId = 0;
        break;
    case ai::StreamEvent::Type::Cancelled:
        m_aiStreaming = false;
        m_aiActiveId = 0;
        break;
    }
}

// ---------------------------------------------------------------------------
// Per-frame update
// ---------------------------------------------------------------------------

void AudioSession::update(uint64_t nowMs)
{
    (void)nowMs;
    if (m_transcribing || m_transcriber != nullptr) {
        if (!m_transcribing) {
            startNextTranscription();
        }
        TranscriptionResult result;
        if (m_transcriptionJob.poll(&result)) {
            if (!m_transcriptionJob.lastFailure().empty()) {
                result.ok = false;
                result.error = m_transcriptionJob.lastFailure();
                result.retryable = true;
            }
            m_transcribing = false;
            handleTranscriptionResult(result);
            startNextTranscription();
        }
    }

    if (m_recording && !m_utteranceQueue.empty() && !m_transcribing) {
        startNextTranscription();
    }
}

// ---------------------------------------------------------------------------
// Devices and provider status
// ---------------------------------------------------------------------------

float AudioSession::microphoneLevel() const
{
    return m_capture.microphoneLevel();
}

float AudioSession::systemLevel() const
{
    return m_capture.systemAudioLevel();
}

std::vector<AudioDeviceInfo> AudioSession::captureDevices()
{
    return WasapiAudioCapture::listCaptureDevices();
}

std::vector<AudioDeviceInfo> AudioSession::renderDevices()
{
    return WasapiAudioCapture::listRenderDevices();
}

std::vector<TranscriptionProviderInfo> AudioSession::providerStatus() const
{
    std::vector<TranscriptionProviderInfo> providers = m_transcriber
        ? m_transcriber->providers(true, true, false)
        : whisperProviderCatalog(true, true, false);
    if (!m_settings.preferredProvider.empty()) {
        std::stable_sort(providers.begin(), providers.end(),
            [this](const TranscriptionProviderInfo& a,
                   const TranscriptionProviderInfo& b) {
                const bool aPreferred = a.id == m_settings.preferredProvider;
                const bool bPreferred = b.id == m_settings.preferredProvider;
                return aPreferred && !bPreferred;
            });
    }
    return providers;
}

std::string AudioSession::activeProviderName() const
{
    const std::vector<TranscriptionProviderInfo> providers = providerStatus();
    const int index = selectTranscriptionProvider(providers, 0);
    if (index < 0) {
        return "None configured";
    }
    return providers[static_cast<size_t>(index)].name;
}

void AudioSession::answerLastDetectedQuestion()
{
    if (!m_lastDetectedQuestion.empty()) {
        submitQuestionToAi(m_lastDetectedQuestion);
    }
}

// ---------------------------------------------------------------------------
// Log and transcript helpers
// ---------------------------------------------------------------------------

void AudioSession::appendLog(Speaker speaker, const std::string& text,
                             bool isQuestion, bool isError)
{
    AudioLogEntry entry;
    entry.timestampMs = nowMilliseconds();
    entry.speaker = speaker;
    entry.text = text;
    entry.isQuestion = isQuestion;
    entry.isError = isError;
    m_log.push_back(std::move(entry));
    if (m_log.size() > 500) {
        m_log.erase(m_log.begin());
    }
}

void AudioSession::clearLog()
{
    m_log.clear();
    m_lastSubmittedQuestion.clear();
    m_lastDetectedQuestion.clear();
}

std::string AudioSession::recentFinalTranscript(size_t maxChars) const
{
    std::string result;
    for (size_t i = m_log.size(); i > 0; --i) {
        const AudioLogEntry& entry = m_log[i - 1];
        if (entry.isError || entry.speaker == Speaker::System) {
            continue;
        }
        const std::string line =
            std::string(interview::speakerPrefix(entry.speaker)) + " " + entry.text;
        if (!result.empty() && result.size() + line.size() + 1 > maxChars) {
            break;
        }
        result = result.empty() ? line : line + "\n" + result;
        if (result.size() >= maxChars) {
            break;
        }
    }
    if (result.size() > maxChars) {
        result.resize(maxChars);
    }
    return result;
}

} // namespace answered::audio
