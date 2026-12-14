#include "pch.h"
#include "audio/WhisperTranscriber.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "ai/AiCredentials.h"
#include "audio/WavWriter.h"

namespace answered::audio {

namespace {

constexpr size_t kMaxResponseBytes = 1024u * 1024u;
constexpr size_t kMaxAudioBytes = 20u * 1024u * 1024u;

std::string toLowerAscii(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

std::string trim(const std::string& value)
{
    const size_t begin = value.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return {};
    }
    const size_t end = value.find_last_not_of(" \t\r\n");
    return value.substr(begin, end - begin + 1);
}

// Removes bracketed non-speech markers ("[Music]", "(applause)") and drops the
// well-known Whisper silence hallucinations. A real short answer ("Yes.")
// is kept.
std::string cleanTranscript(const std::string& raw)
{
    std::string text;
    text.reserve(raw.size());
    bool inBracket = false;
    char bracketStart = 0;
    for (char ch : raw) {
        if (!inBracket && (ch == '[' || ch == '(')) {
            inBracket = true;
            bracketStart = ch;
            continue;
        }
        if (inBracket) {
            if ((bracketStart == '[' && ch == ']') ||
                (bracketStart == '(' && ch == ')')) {
                inBracket = false;
            }
            continue;
        }
        text.push_back(ch);
    }
    text = trim(text);
    // Collapse whitespace left by removed markers.
    std::string collapsed;
    bool lastWasSpace = false;
    for (char ch : text) {
        if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') {
            if (!lastWasSpace && !collapsed.empty()) {
                collapsed.push_back(' ');
            }
            lastWasSpace = true;
        } else {
            collapsed.push_back(ch);
            lastWasSpace = false;
        }
    }
    text = trim(collapsed);

    const std::string lower = toLowerAscii(text);
    if (lower.empty() || lower == "you" || lower == "thank you." ||
        lower == "thank you" || lower == "thanks for watching!" ||
        lower == "thanks for watching" || lower == "thank you for watching." ||
        lower == "please subscribe." || lower == "bye." || lower == "..." ||
        lower == ".") {
        return {};
    }
    return text;
}

} // namespace

std::string normalizeWhisperLanguage(const std::string& language, std::string* note)
{
    if (note != nullptr) {
        note->clear();
    }
    if (language.empty() || language == "auto") {
        return {};
    }
    if (language == "en" || language == "hi") {
        return language;
    }
    if (language == "en-IN") {
        if (note != nullptr) {
            *note = "The API accepts ISO-639-1 codes; English (India) is sent as \"en\".";
        }
        return "en";
    }
    if (note != nullptr) {
        *note = "Unsupported language code; auto-detect is used.";
    }
    return {};
}

std::vector<TranscriptionProviderInfo> whisperProviderCatalog(bool groqEnabled,
                                                              bool openAiEnabled,
                                                              bool geminiEnabled)
{
    std::vector<TranscriptionProviderInfo> providers;
    TranscriptionProviderInfo groq;
    groq.id = "groq";
    groq.name = "Groq Whisper";
    groq.endpoint = "https://api.groq.com/openai/v1/audio/transcriptions";
    groq.model = "whisper-large-v3-turbo";
    groq.enabled = groqEnabled;
    providers.push_back(groq);

    TranscriptionProviderInfo openai;
    openai.id = "openai";
    openai.name = "OpenAI Whisper";
    openai.endpoint = "https://api.openai.com/v1/audio/transcriptions";
    openai.model = "whisper-1";
    openai.enabled = openAiEnabled;
    providers.push_back(openai);

    TranscriptionProviderInfo gemini;
    gemini.id = "gemini";
    gemini.name = "Gemini";
    gemini.endpoint = "https://generativelanguage.googleapis.com";
    gemini.model = "gemini";
    gemini.enabled = geminiEnabled;
    gemini.supported = false;
    gemini.note = "Gemini transcription is not supported by this build: the "
                  "existing Gemini integration has no audio transcription "
                  "request format. Configure Groq or OpenAI.";
    providers.push_back(gemini);
    return providers;
}

int selectTranscriptionProvider(const std::vector<TranscriptionProviderInfo>& providers,
                                int startIndex)
{
    for (int i = std::max(0, startIndex); i < static_cast<int>(providers.size()); ++i) {
        const TranscriptionProviderInfo& provider = providers[static_cast<size_t>(i)];
        if (provider.enabled && provider.hasCredential && provider.supported) {
            return i;
        }
    }
    return -1;
}

std::string buildWhisperMultipart(const std::string& boundary,
                                 const std::string& model,
                                 const std::string& language,
                                 const std::vector<unsigned char>& wav)
{
    std::string body;
    const auto field = [&body, &boundary](const char* name, const std::string& value) {
        body += "--" + boundary + "\r\n";
        body += "Content-Disposition: form-data; name=\"";
        body += name;
        body += "\"\r\n\r\n";
        body += value;
        body += "\r\n";
    };

    field("model", model);
    field("response_format", "json");
    if (!language.empty()) {
        field("language", language);
    }

    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\n";
    body += "Content-Type: audio/wav\r\n\r\n";
    body.append(reinterpret_cast<const char*>(wav.data()), wav.size());
    body += "\r\n--" + boundary + "--\r\n";
    return body;
}

std::string parseWhisperResponse(const std::string& json, std::string* error)
{
    if (error != nullptr) {
        error->clear();
    }
    try {
        const nlohmann::json parsed = nlohmann::json::parse(json);
        if (!parsed.is_object() || !parsed.contains("text") || !parsed["text"].is_string()) {
            if (error != nullptr) {
                *error = "The transcription response did not contain text.";
            }
            return {};
        }
        return cleanTranscript(parsed["text"].get<std::string>());
    } catch (...) {
        if (error != nullptr) {
            *error = "The transcription response was not valid JSON.";
        }
        return {};
    }
}

const wchar_t* WhisperTranscriber::groqEndpoint()
{
    return L"https://api.groq.com/openai/v1/audio/transcriptions";
}

const wchar_t* WhisperTranscriber::openAiEndpoint()
{
    return L"https://api.openai.com/v1/audio/transcriptions";
}

size_t WhisperTranscriber::maxAudioBytes()
{
    return kMaxAudioBytes;
}

WhisperTranscriber::WhisperTranscriber(ai::CredentialStore* credentials)
    : m_credentials(credentials)
{
}

std::vector<TranscriptionProviderInfo> WhisperTranscriber::providers(
    bool groqEnabled, bool openAiEnabled, bool geminiEnabled) const
{
    std::vector<TranscriptionProviderInfo> providers =
        whisperProviderCatalog(groqEnabled, openAiEnabled, geminiEnabled);
    for (TranscriptionProviderInfo& provider : providers) {
        // Credential presence only; the key is never read into this list.
        provider.hasCredential =
            m_credentials != nullptr && m_credentials->exists(provider.id);
    }
    return providers;
}

TranscriptionResult WhisperTranscriber::transcribeWith(
    const TranscriptionProviderInfo& provider, const std::string& apiKey,
    const TranscriptionRequest& request, const ai::CancellationToken& token) const
{
    TranscriptionResult result;
    result.provider = provider.id;

    if (!provider.supported) {
        result.error = provider.note.empty()
            ? provider.name + " does not support audio transcription."
            : provider.note;
        return result;
    }
    if (apiKey.empty()) {
        result.error = "No API key is configured for " + provider.name + ".";
        result.authFailure = true;
        return result;
    }
    if (request.pcm.empty()) {
        result.error = "The utterance is empty.";
        return result;
    }

    const std::vector<unsigned char> wav =
        makeWavPcm16(request.pcm, request.sampleRate);
    if (wav.size() > kMaxAudioBytes) {
        result.error = "The utterance exceeds the maximum audio size.";
        return result;
    }

    std::string languageNote;
    const std::string language = normalizeWhisperLanguage(request.language, &languageNote);
    const std::string boundary = "----AnsweredBoundary7d91f3a2";
    const std::string body =
        buildWhisperMultipart(boundary, provider.model, language, wav);

    ai::HttpRequest http;
    http.url = std::wstring(provider.endpoint.begin(), provider.endpoint.end());
    http.method = L"POST";
    http.contentType = std::wstring(L"multipart/form-data; boundary=") +
        std::wstring(boundary.begin(), boundary.end());
    http.headers.push_back(ai::HttpHeader{
        L"Authorization", L"Bearer " + std::wstring(apiKey.begin(), apiKey.end()) });
    http.headers.push_back(ai::HttpHeader{ L"Accept", L"application/json" });
    http.body = body;

    int status = 0;
    std::string responseBody;
    ai::HttpTimeouts timeouts;
    timeouts.connectMs = 10000;
    timeouts.sendMs = 30000;
    timeouts.receiveMs = 60000;

    const ai::HttpResult httpResult = ai::HttpClient::perform(
        http, token, timeouts,
        [&status](const ai::HttpResponseHead& head) {
            status = head.status;
            return true;
        },
        [&responseBody](std::string_view chunk) {
            if (responseBody.size() < kMaxResponseBytes) {
                const size_t room = kMaxResponseBytes - responseBody.size();
                responseBody.append(chunk.data(), std::min(chunk.size(), room));
            }
            return true;
        });

    result.httpStatus = status;

    if (httpResult.outcome == ai::HttpOutcome::Cancelled) {
        result.error = "Transcription cancelled.";
        return result;
    }
    if (httpResult.outcome == ai::HttpOutcome::TimedOut) {
        result.error = "The transcription request timed out.";
        result.retryable = true;
        return result;
    }
    if (httpResult.outcome == ai::HttpOutcome::NetworkError) {
        result.error = "The transcription service could not be reached.";
        result.retryable = true;
        return result;
    }
    if (httpResult.outcome == ai::HttpOutcome::InvalidRequest) {
        result.error = "The transcription request was invalid.";
        return result;
    }

    if (status == 401 || status == 403) {
        result.error = provider.name + " rejected the API key (HTTP " +
            std::to_string(status) + ").";
        result.authFailure = true;
        return result;
    }
    if (status == 429) {
        result.error = provider.name + " is rate limiting requests.";
        result.retryable = true;
        return result;
    }
    if (status >= 500) {
        result.error = provider.name + " reported a server error (HTTP " +
            std::to_string(status) + ").";
        result.retryable = true;
        return result;
    }
    if (status < 200 || status >= 300) {
        result.error = provider.name + " returned HTTP " + std::to_string(status) + ".";
        return result;
    }

    std::string parseError;
    const std::string text = parseWhisperResponse(responseBody, &parseError);
    if (!parseError.empty()) {
        result.error = parseError;
        result.retryable = true;
        return result;
    }
    if (text.empty()) {
        // Silence or a pure noise marker: not an error, an empty utterance.
        result.ok = true;
        result.text.clear();
        return result;
    }

    result.ok = true;
    result.text = text;
    return result;
}

} // namespace answered::audio
