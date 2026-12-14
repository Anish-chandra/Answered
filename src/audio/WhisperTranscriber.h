#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ai/AiHttp.h"
#include "ai/AiTypes.h"

namespace answered::ai {
class CredentialStore;
}

namespace answered::audio {

struct TranscriptionProviderInfo
{
    std::string id;    // "groq", "openai", "gemini"
    std::string name;
    std::string endpoint;
    std::string model;
    bool hasCredential{false};
    bool enabled{true};
    bool supported{true};
    std::string note;
};

struct TranscriptionRequest
{
    std::vector<int16_t> pcm;
    uint32_t sampleRate{16000};
    std::string language; // "", "en", "en-IN", "hi"
};

struct TranscriptionResult
{
    bool ok{false};
    std::string text;
    std::string provider;
    std::string error;
    int httpStatus{0};
    bool retryable{false};   // network, timeout, 429, 5xx
    bool authFailure{false}; // 401/403: do not hide a bad key by falling back
};

// Normalizes the UI language choice to what the Whisper APIs accept.
// "en-IN" becomes "en" (the API only accepts ISO-639-1); "" omits the field
// (auto-detect). Unsupported values return "" with a note.
std::string normalizeWhisperLanguage(const std::string& language, std::string* note);

// Provider metadata in the default priority order:
// Groq Whisper, OpenAI Whisper, Gemini (reported unsupported).
std::vector<TranscriptionProviderInfo> whisperProviderCatalog(bool groqEnabled,
                                                              bool openAiEnabled,
                                                              bool geminiEnabled);

// Pure: first enabled + configured + supported provider at or after
// startIndex. Returns -1 when none is usable.
int selectTranscriptionProvider(const std::vector<TranscriptionProviderInfo>& providers,
                                int startIndex = 0);

// Pure: multipart/form-data body for the Whisper endpoints.
std::string buildWhisperMultipart(const std::string& boundary,
                                 const std::string& model,
                                 const std::string& language,
                                 const std::vector<unsigned char>& wav);

// Pure: extracts {"text": ...} and removes obvious silence hallucinations
// without deleting legitimate short answers.
std::string parseWhisperResponse(const std::string& json, std::string* error);

// Whisper transcription client. The API key is supplied per call (loaded from
// the DPAPI credential store by the caller) and never stored or logged.
class WhisperTranscriber
{
public:
    static const wchar_t* groqEndpoint();
    static const wchar_t* openAiEndpoint();
    static size_t maxAudioBytes();

    explicit WhisperTranscriber(ai::CredentialStore* credentials);

    // Provider list with credential presence (keys are never exposed).
    std::vector<TranscriptionProviderInfo> providers(bool groqEnabled = true,
                                                    bool openAiEnabled = true,
                                                    bool geminiEnabled = false) const;

    // Blocking single-provider request. Call from a worker thread only.
    TranscriptionResult transcribeWith(const TranscriptionProviderInfo& provider,
                                       const std::string& apiKey,
                                       const TranscriptionRequest& request,
                                       const ai::CancellationToken& token) const;

private:
    ai::CredentialStore* m_credentials{nullptr};
};

} // namespace answered::audio
