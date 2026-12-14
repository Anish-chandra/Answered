// Automated tests for the Phase 5B AI engine foundation.
// 
// Covers the engine (worker, event ordering, cancellation, duplicate
// rejection, late events, shutdown), the WinHTTP transport against a local
// test server (streaming, HTTP errors, network failure, timeout,
// cancellation), DPAPI credential storage and SSE framing.
//
// The mock provider lives only in this test file - production code contains
// no fake providers or fake successful responses.

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shlobj.h>

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "ai/AiCredentials.h"
#include "ai/AiEngine.h"
#include "ai/AiHttp.h"
#include "ai/AiProvider.h"
#include "ai/AiProviderRegistry.h"
#include "ai/ConnectionTest.h"
#include "ai/ImagePayload.h"
#include "ai/providers/AnthropicProvider.h"
#include "ai/providers/DeepSeekProvider.h"
#include "ai/providers/GeminiProvider.h"
#include "ai/providers/GroqProvider.h"
#include "ai/providers/OllamaProvider.h"
#include "ai/providers/OpenAiProvider.h"
#include "ai/providers/ZaiProvider.h"
#include "ai/SystemPromptBuilder.h"
#include "core/AiProfile.h"
#include "core/AiProfileManager.h"
#include "core/AiSettingsResolver.h"
#include "core/AsyncJob.h"
#include "core/BackgroundWindowResolver.h"
#include "core/AttachmentSet.h"
#include "core/ConfigManager.h"
#include "core/ContextBudget.h"
#include "core/ContextBuilder.h"
#include "core/ConversationManager.h"
#include "core/DocumentExtractor.h"
#include "core/ImageData.h"
#include "core/PngEncoder.h"
#include "core/SafeWin32.h"
#include "core/ScreenCapture.h"
#include "core/ScreenInspection.h"
#include "core/Win32Handles.h"
#include "core/HotkeyBinding.h"
#include "interview/InterviewContext.h"
#include "interview/PcmConverter.h"
#include "interview/QuestionDetector.h"
#include "interview/TranscriptManager.h"
#include "interview/AudioCaptureService.h"
#include "interview/MoonshineProvider.h"
#include "audio/UtteranceSegmenter.h"
#include "audio/WavWriter.h"
#include "audio/WhisperTranscriber.h"
#include "audio/RoutingRules.h"
#include "core/ConversationExporter.h"
#include "core/Logger.h"
#include "core/Utf8.h"
#include "ui/CaptureFlowState.h"
#include "ui/CaptureGeometry.h"
#include "ui/DashboardModules.h"
#include "ui/Theme.h"

using namespace answered;
using namespace answered::ai;
using namespace answered::interview;
using namespace answered::audio;
using namespace std;
using std::string;
using std::vector;
using std::wstring;

// Tagged union discrimination: use eventType() and StreamEvent::Type
inline bool isStreamStarted(const StreamEvent& event) {
    return eventType(event) == StreamEvent::Type::Started;
}
inline bool isStreamTextDelta(const StreamEvent& event) {
    return eventType(event) == StreamEvent::Type::TextDelta;
}
inline bool isStreamError(const StreamEvent& event) {
    return eventType(event) == StreamEvent::Type::Error;
}
inline bool isStreamCompleted(const StreamEvent& event) {
    return eventType(event) == StreamEvent::Type::Completed;
}
inline bool isStreamCancelled(const StreamEvent& event) {
    return eventType(event) == StreamEvent::Type::Cancelled;
}
using answered::ai::eventRequestId;
using answered::ai::eventPayload;

// Helper constructors
inline StreamEvent makeStartedEvent(uint64_t requestId, const std::string& providerId,
                                    const std::string& model) {
    StreamEvent ev; ev.type = StreamEvent::Type::Started; ev.requestId = requestId;
    ev.started.providerId = providerId; ev.started.model = model; return ev;
}
inline StreamEvent makeTextDeltaEvent(uint64_t requestId, const std::string& delta) {
    StreamEvent ev; ev.type = StreamEvent::Type::TextDelta; ev.requestId = requestId;
    ev.delta.delta = delta; return ev;
}
inline StreamEvent makeErrorEvent(uint64_t requestId, int httpStatus,
                                 const std::string& detail,
                                 const std::string& userMessage, bool retryable) {
    StreamEvent ev; ev.type = StreamEvent::Type::Error; ev.requestId = requestId;
    ev.error.error.httpStatus = httpStatus; ev.error.error.detail = detail;
    ev.error.error.userMessage = userMessage; ev.error.error.retryable = retryable; return ev;
}
inline StreamEvent makeCompletedEvent(uint64_t requestId, const std::string& text,
                                      int totalTokens, const std::string& providerId,
                                      const std::string& model) {
    StreamEvent ev; ev.type = StreamEvent::Type::Completed; ev.requestId = requestId;
    ev.completed.text = text; ev.completed.totalTokens = totalTokens;
    ev.completed.providerId = providerId; ev.completed.model = model; return ev;
}
inline StreamEvent makeCancelledEvent(uint64_t requestId) {
    StreamEvent ev; ev.type = StreamEvent::Type::Cancelled; ev.requestId = requestId;
    ev.cancelled.requestId = requestId; return ev;
}

// Test framework
namespace {
int g_checks = 0, g_failures = 0;
void check(bool cond, const char* expr, const char* file, int line) {
    ++g_checks; if (!cond) { ++g_failures; std::printf("FAIL %s:%d  %s\n", file, line, expr); }
}
#define CHECK(expr) check((expr), #expr, __FILE__, __LINE__)
void section(const char* name) { std::printf("-- %s\n", name); }
ULONGLONG nowMs() { return GetTickCount64(); }
std::vector<StreamEvent> collectUntilTerminal(AiEngine& engine, uint64_t id, int timeoutMs = 5000) {
    std::vector<StreamEvent> collected;
    const ULONGLONG deadline = nowMs() + timeoutMs;
    while (nowMs() < deadline) {
        auto events = engine.pollEvents();
        for (auto& event : events) {
            uint64_t eventId = eventRequestId(event);
            collected.push_back(std::move(event));
            if (eventId == id && (isStreamCompleted(collected.back()) ||
                                  isStreamError(collected.back()) ||
                                  isStreamCancelled(collected.back()))) return collected;
        }
        Sleep(5);
    }
    return collected;
}

// Mock provider
class MockProvider : public Provider {
public:
    struct Options { std::vector<std::string> deltas{"Hello", ", ", "world"};
        int delayPerDeltaMs{0}; bool failAfterDeltas{false};
        ErrorInfo failure; bool requiresKey{false}; int totalTokens{7};
        Options() = default;
    };
    explicit MockProvider(Options o, std::string id = "mock")
        : m_options(std::move(o)), m_id(std::move(id)) {
        m_options.failure.category = ErrorCategory::Provider;
        m_options.failure.detail = "Mock provider failure";
        m_options.failure.userMessage = "mock";
        m_options.failure.retryable = false;
    }
    const char* id() const override { return m_id.c_str(); }
    const char* displayName() const override { return "Mock Provider"; }
    ProviderCapabilities capabilities() const override {
        ProviderCapabilities c; c.streaming = true;
        c.requiresApiKey = m_options.requiresKey; return c;
    }
    HttpRequest buildRequest(const Request&, const std::string&) const override { return {}; }
    std::unique_ptr<StreamSession> createSession(const Request&) const override { return nullptr; }
    bool executeLocally(const Request& request, EventSink& sink,
                        const CancellationToken& token) const override {
        sink.emit(request.id, makeStartedEvent(request.id, id(), request.model));
        std::string text;
        for (const auto& delta : m_options.deltas) {
            for (int w = 0; w < m_options.delayPerDeltaMs; w += 10) {
                if (token.isCancelled()) { sink.emit(request.id, makeCancelledEvent(request.id)); return true; }
                Sleep(10);
                if (token.isCancelled()) { sink.emit(request.id, makeCancelledEvent(request.id)); return true; }
            }
            text += delta;
            sink.emit(request.id, makeTextDeltaEvent(request.id, delta));
        }
        if (m_options.failAfterDeltas) {
            sink.emit(request.id, makeErrorEvent(request.id, m_options.failure.httpStatus,
                                                 m_options.failure.detail,
                                                 m_options.failure.userMessage, m_options.failure.retryable));
            return true;
        }
        Response r; r.requestId = request.id; r.text = text;
        r.status = CompletionStatus::Type::Completed;
        r.providerId = id(); r.model = request.model;
        r.usage.totalTokens = m_options.totalTokens;
        sink.emit(request.id, makeCompletedEvent(request.id, text, m_options.totalTokens,
                                                 id(), request.model));
        return true;
    }
private:
    Options m_options; std::string m_id;
};

// Test server
class TestServer {
public:
    enum class Mode { Ok, Stream, NotFound, Hang, Drop, Script };
    TestServer(Mode mode, std::string sr = {}, int sc = 0, int sdm = 0)
        : m_mode(mode), m_scriptResponse(std::move(sr)), m_scriptChunk(sc), m_scriptDelayMs(sdm) {}
    ~TestServer() { stop(); }
    bool start() {
        m_listen = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (m_listen == INVALID_SOCKET) return false;
        sockaddr_in addr{}; addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); addr.sin_port = 0;
        if (::bind(m_listen, (sockaddr*)&addr, sizeof(addr)) != 0) { closesocket(m_listen); return false; }
        int len = sizeof(addr);
        if (getsockname(m_listen, (sockaddr*)&addr, &len) != 0) { closesocket(m_listen); return false; }
        m_port = ntohs(addr.sin_port);
        if (listen(m_listen, 4) != 0) { closesocket(m_listen); return false; }
        m_thread = thread([this] { serve(); });
        return true;
    }
    void stop() {
        m_stop = true;
        if (m_listen != INVALID_SOCKET) { closesocket(m_listen); m_listen = INVALID_SOCKET; }
        if (m_thread.joinable()) m_thread.join();
    }
    std::wstring url(const wchar_t* p) const { return L"http://127.0.0.1:" + std::to_wstring(m_port) + p; }
    std::string lastRequest() const {
        lock_guard<mutex> lock(m_requestMutex); return m_lastRequest;
    }
private:
    void sendAll(SOCKET c, const char* d, int l) {
        int s = 0; while (s < l) { int w = send(c, d + s, l - s, 0); if (w <= 0) return; s += w; }
    }
    void serve() {
        while (!m_stop) {
            SOCKET cl = accept(m_listen, nullptr, nullptr);
            if (cl == INVALID_SOCKET) return;
            char buf[4096]; int t = 0;
            while (t < 4095) { int r = recv(cl, buf + t, 4095 - t, 0); if (r <= 0) break;
                t += r; buf[t] = 0; if (strstr(buf, "\r\n\r\n")) break; }
            lock_guard<mutex> lock(m_requestMutex);
            m_lastRequest.assign(buf, t);
            switch (m_mode) {
            case Mode::Ok: {
                const char* body = "hello from test";
                std::string response = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: "
                    + to_string(strlen(body)) + "\r\nConnection: close\r\n\r\n" + body;
                sendAll(cl, response.c_str(), (int)response.size());
                break;
            }
            case Mode::Stream: {
                const char* header = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: 16\r\nConnection: close\r\n\r\n";
                sendAll(cl, header, (int)strlen(header));
                const char* chunks[] = { "alpha ", "beta ", "gamma" };
                for (const char* ch : chunks) { sendAll(cl, ch, (int)strlen(ch)); Sleep(80); }
                break;
            }
            case Mode::NotFound: {
                const char* body = "{\"error\":\"not found\"}";
                std::string response = "HTTP/1.1 404 Not Found\r\nContent-Type: application/json\r\nContent-Length: "
                    + to_string(strlen(body)) + "\r\nConnection: close\r\n\r\n" + body;
                sendAll(cl, response.c_str(), (int)response.size());
                break;
            }
            case Mode::Hang: {
                const char* header = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n";
                sendAll(cl, header, (int)strlen(header));
                Sleep(1500);
                break;
            }
            case Mode::Drop: break;
            case Mode::Script: {
                int off = 0;
                while (off < (int)m_scriptResponse.size() && !m_stop) {
                    int len = m_scriptChunk > 0 ? min(m_scriptChunk, (int)m_scriptResponse.size() - off) :
                        (int)m_scriptResponse.size() - off;
                    sendAll(cl, m_scriptResponse.data() + off, len);
                    off += len;
                    if (m_scriptDelayMs > 0) Sleep(m_scriptDelayMs);
                }
                break;
            }
            }
            Sleep(100); shutdown(cl, SD_BOTH); closesocket(cl);
        }
    }
    Mode m_mode;
    std::string m_scriptResponse;
    int m_scriptChunk{0}, m_scriptDelayMs{0};
    mutable mutex m_requestMutex;
    std::string m_lastRequest;
    SOCKET m_listen{INVALID_SOCKET};
    int m_port{0};
    atomic<bool> m_stop{false};
    thread m_thread;
};

// Engine tests
void testEngineStreaming() {
    section("engine: submit, stream order, final response");
    AiEngine engine; CHECK(engine.initialize()); CHECK(engine.isInitialized()); CHECK(!engine.isBusy());
    engine.registry().registerProvider(make_unique<MockProvider>(MockProvider::Options{}, "mock"));
    CHECK(engine.registry().size() == 1); CHECK(engine.registry().find("mock") != nullptr);
    Request r; r.providerId = "mock"; r.model = "mock-1";
    r.messages.push_back(ChatMessage{Role::User, "hi"});
    uint64_t id = engine.submit(move(r)); CHECK(id != 0); CHECK(engine.isBusy());
    CHECK(engine.activeRequestId() == id);
    auto events = collectUntilTerminal(engine, id); CHECK(events.size() == 5);
    if (events.size() == 5) {
        CHECK(isStreamStarted(events[0]));
        CHECK(isStreamTextDelta(events[1]));
        if (auto* d = static_cast<const StreamEvent::TextDeltaPayload*>(eventPayload(events[1]))) CHECK(d->delta == "Hello");
        if (auto* d = static_cast<const StreamEvent::TextDeltaPayload*>(eventPayload(events[2]))) CHECK(d->delta == ", ");
        if (auto* d = static_cast<const StreamEvent::TextDeltaPayload*>(eventPayload(events[3]))) CHECK(d->delta == "world");
        CHECK(isStreamCompleted(events[4]));
        if (auto* c = static_cast<const StreamEvent::CompletedPayload*>(eventPayload(events[4]))) {
            CHECK(c->text == "Hello, world"); CHECK(c->type == CompletionStatus::Type::Completed);
            CHECK(c->totalTokens == 7);
        }
    }
    for (auto& e : events) CHECK(eventRequestId(e) == id);
    Sleep(50); CHECK(!engine.isBusy());
    engine.shutdown(); CHECK(!engine.isInitialized());
}

void testWorkerDoesNotBlock() {
    section("engine: submit is non-blocking");
    AiEngine engine; engine.initialize();
    MockProvider::Options o; o.deltas = {"a", "b", "c"}; o.delayPerDeltaMs = 100;
    engine.registry().registerProvider(make_unique<MockProvider>(o, "slow"));
    Request r; r.providerId = "slow";
    ULONGLONG start = nowMs();
    uint64_t id = engine.submit(move(r)); CHECK(id != 0); CHECK(nowMs() - start < 50);
    engine.pollEvents();
    collectUntilTerminal(engine, id);
    engine.shutdown();
}

void testDuplicateSubmission() {
    section("engine: duplicate submission rejected");
    AiEngine engine; engine.initialize();
    MockProvider::Options o; o.deltas = {"x"}; o.delayPerDeltaMs = 150;
    engine.registry().registerProvider(make_unique<MockProvider>(o, "slow"));
    Request first; first.providerId = "slow";
    uint64_t id = engine.submit(move(first)); CHECK(id != 0);
    Request second; second.providerId = "slow";
    CHECK(engine.submit(move(second)) == 0);
    collectUntilTerminal(engine, id);
    engine.shutdown();
}

void testCancellation() {
    section("engine: cancellation");
    AiEngine engine; engine.initialize();
    MockProvider::Options o; o.deltas = {"1","2","3","4","5","6","7","8"}; o.delayPerDeltaMs = 60;
    engine.registry().registerProvider(make_unique<MockProvider>(o, "slow"));
    Request r; r.providerId = "slow";
    uint64_t id = engine.submit(move(r)); CHECK(id != 0); Sleep(100);
    engine.cancel(id);
    auto events = collectUntilTerminal(engine, id);
    CHECK(!events.empty()); CHECK(isStreamCancelled(events.back()));
    bool completed = false;
    for (auto& e : events) if (isStreamCompleted(e)) completed = true;
    CHECK(!completed);
    engine.shutdown();
}

void testMissingCredential() {
    section("engine: missing credential");
    AiEngine engine; engine.initialize();
    MockProvider::Options o; o.requiresKey = true;
    engine.registry().registerProvider(make_unique<MockProvider>(o, "needs-key"));
    Request r; r.providerId = "needs-key";
    uint64_t id = engine.submit(move(r)); CHECK(id != 0);
    auto events = collectUntilTerminal(engine, id); CHECK(events.size() == 1);
    if (!events.empty() && isStreamError(events[0])) {
        const auto* e = static_cast<const StreamEvent::ErrorPayload*>(eventPayload(events[0]));
        CHECK(e != nullptr && e->error.category == ErrorCategory::Provider);
    }
    engine.shutdown();
}

void testUnknownProvider() {
    section("engine: unknown provider");
    AiEngine engine; engine.initialize();
    Request r; r.providerId = "does-not-exist";
    uint64_t id = engine.submit(move(r)); CHECK(id != 0);
    auto events = collectUntilTerminal(engine, id); CHECK(events.size() == 1);
    if (!events.empty() && isStreamError(events[0])) {
        const auto* e = static_cast<const StreamEvent::ErrorPayload*>(eventPayload(events[0])); CHECK(e->error.category == ErrorCategory::Internal);
    }
    engine.shutdown();
}

void testLateEventsAreSeparated() {
    section("engine: late events keep their own request id");
    AiEngine engine; engine.initialize();
    MockProvider::Options o; o.deltas = {"a","b","c","d"}; o.delayPerDeltaMs = 40;
    engine.registry().registerProvider(make_unique<MockProvider>(o, "slow"));
    Request first; first.providerId = "slow";
    uint64_t firstId = engine.submit(move(first));
    Sleep(60); engine.cancel(firstId);
    collectUntilTerminal(engine, firstId);
    while (engine.isBusy()) Sleep(5);
    Request second; second.providerId = "slow";
    uint64_t secondId = engine.submit(move(second));
    CHECK(secondId != 0 && secondId != firstId);
    auto events = collectUntilTerminal(engine, secondId);
    string streamed;
    for (auto& e : events) {
        if (eventRequestId(e) != secondId) continue;
        if (isStreamTextDelta(e)) {
            auto* d = static_cast<const StreamEvent::TextDeltaPayload*>(eventPayload(e));
            streamed += d->delta;
        }
    }
    CHECK(streamed == "abcd");
    engine.shutdown();
}

void testShutdownJoinsWorker() {
    section("engine: shutdown cancels and joins");
    AiEngine engine; engine.initialize();
    MockProvider::Options o; o.deltas = {"1","2","3","4","5","6","7","8","9","10"}; o.delayPerDeltaMs = 100;
    engine.registry().registerProvider(make_unique<MockProvider>(o, "slow"));
    Request r; r.providerId = "slow";
    CHECK(engine.submit(move(r)) != 0); Sleep(50);
    ULONGLONG start = nowMs();
    engine.shutdown();
    CHECK(nowMs() - start < 3000);
    CHECK(!engine.isInitialized());
    Request later; later.providerId = "slow";
    CHECK(engine.submit(move(later)) == 0);
}

// HTTP tests
struct HttpCollector { std::string body; int status{0}; };
HttpResult performCollect(HttpCollector& collector, const std::wstring& url,
                        const CancellationToken& token, int totalMs) {
    HttpRequest req; req.url = url; req.body = "{}"; req.proxyMode = HttpProxyMode::Direct;
    HttpTimeouts tos; tos.receiveMs = totalMs;
    return HttpClient::perform(req, token, tos,
        [&collector](const HttpResponseHead& head) { collector.status = head.status; return true; },
        [&collector](string_view chunk) { collector.body.append(chunk); return true; });
}

void testHttpStreaming() {
    section("http: streaming reads preserve order");
    TestServer server(TestServer::Mode::Stream); CHECK(server.start());
    HttpCollector col; CancellationToken tok;
    auto r = performCollect(col, server.url(L"/stream"), tok, 5000);
    CHECK(r.outcome == HttpOutcome::Ok); CHECK(col.status == 200); CHECK(col.body == "alpha beta gamma");
    server.stop();
}

void testHttpNotFound() {
    section("http: HTTP error status is reported");
    TestServer server(TestServer::Mode::NotFound); CHECK(server.start());
    HttpCollector col; CancellationToken tok;
    auto r = performCollect(col, server.url(L"/missing"), tok, 5000);
    CHECK(r.outcome == HttpOutcome::Ok); CHECK(col.status == 404); CHECK(!col.body.empty());
    server.stop();
}

void testHttpNetworkFailure() {
    section("http: connection failure");
    HttpCollector col; CancellationToken tok;
    HttpRequest req; req.url = L"http://127.0.0.1:1/nothing"; req.proxyMode = HttpProxyMode::Direct;
    HttpTimeouts tos;
    auto r = HttpClient::perform(req, tok, tos, nullptr,
        [&col](string_view chunk) { col.body.append(chunk); return true; });
    CHECK(r.outcome == HttpOutcome::NetworkError); CHECK(!r.message.empty());
}

void testHttpTimeout() {
    section("http: overall deadline");
    TestServer server(TestServer::Mode::Hang); CHECK(server.start());
    HttpCollector col; CancellationToken tok;
    ULONGLONG start = nowMs();
    auto r = performCollect(col, server.url(L"/hang"), tok, 800);
    CHECK(r.outcome == HttpOutcome::TimedOut);
    CHECK(nowMs() - start >= 700 && nowMs() - start < 2000);
    server.stop();
}

void testHttpCancellation() {
    section("http: cancellation during a stalled read");
    TestServer server(TestServer::Mode::Hang); CHECK(server.start());
    CancellationToken tok; thread canceller([&tok] { Sleep(300); tok.cancel(); });
    HttpCollector col;
    ULONGLONG start = nowMs();
    auto r = performCollect(col, server.url(L"/hang"), tok, 10000);
    canceller.join();
    CHECK(r.outcome == HttpOutcome::Cancelled);
    const ULONGLONG elapsed = nowMs() - start;
    printf("  cancel elapsed=%llu ms\n", (unsigned long long)elapsed);
    CHECK(nowMs() - start < 2000);
    server.stop();
}

// Credential tests
void testCredentials() {
    section("credentials: DPAPI save/load/replace/remove");
    const string pid = "p5test"; const string secret = "sk-p5-test-secret-0123456789";
    CredentialStore store;
    CHECK(CredentialStore::isValidProviderId("openai"));
    CHECK(CredentialStore::isValidProviderId("z.ai") == false);
    CHECK(!CredentialStore::isValidProviderId(""));
    store.remove(pid);
    CHECK(!store.exists(pid));
    CHECK(store.load(pid).empty());
    CHECK(store.save(pid, secret));
    CHECK(store.exists(pid));
    { string loaded = store.load(pid); CHECK(loaded == secret); SecureZeroMemory(loaded.data(), loaded.size()); }
    wchar_t appData[MAX_PATH]{};
    SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData);
    wstring file = wstring(appData) + L"\\Answered\\secure\\ai_key_" + answered::from_utf8(pid) + L".dat";
    CHECK(GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES);
    { ifstream stream(file, ios::binary); string blob{istreambuf_iterator<char>(stream), istreambuf_iterator<char>()};
      CHECK(blob.find(secret) == string::npos); }
    const string replacement = "sk-p5-replacement-987654321";
    CHECK(store.save(pid, replacement));
    { string loaded = store.load(pid); CHECK(loaded == replacement); SecureZeroMemory(loaded.data(), loaded.size()); }
    CHECK(store.remove(pid));
    CHECK(!store.exists(pid));
    CHECK(store.load(pid).empty());
}

// SSE framer
void testSseFramer() {
    section("sse: framing across chunk boundaries");
    SseFramer framer; vector<string> frames;
    framer.feed("data: hel", frames); CHECK(frames.empty());
    framer.feed("lo\n\ndata: sec", frames); CHECK(frames.size() == 1 && frames[0] == "hello");
    framer.feed("ond\n", frames); framer.feed("\n", frames);
    CHECK(frames.size() == 2 && frames[1] == "second");
    framer.feed("data: multi\n", frames); framer.feed("data: line\n\n", frames);
    CHECK(frames.size() == 3 && frames[2] == "multi\nline");
    framer.feed("data: caf\xC3", frames); CHECK(frames.size() == 3);
    framer.feed("\xA9\n\n", frames); CHECK(frames.size() == 4 && frames[3] == "caf\xC3\xA9");
    framer.flush(frames); CHECK(frames.size() == 4);
}

// OpenAI provider tests
string httpResponse(const string& status, const string& contentType, const string& body) {
    return "HTTP/1.1 " + status + "\r\nContent-Type: " + contentType +
        "\r\nContent-Length: " + to_string(body.size()) +
        "\r\nConnection: close\r\n\r\n" + body;
}

// Use raw string literal to avoid MSVC parsing issues with embedded quotes/parentheses
string openAiStreamBody() {
    string body =
        "data: {\"id\":\"c1\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\"},\"finish_reason\":null}]}\n\n"
        "data: {\"id\":\"c1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"Hello\"},\"finish_reason\":null}]}\n\n"
        "data: {\"id\":\"c1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\", \"},\"finish_reason\":null}]}\n\n"
        "data: {\"id\":\"c1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"caf\xC3\xA9\"},\"finish_reason\":null}]}\n\n"
        "data: {\"id\":\"c1\",\"choices\":[],\"usage\":{\"prompt_tokens\":5,\"completion_tokens\":3,\"total_tokens\":8}}\n\n"
        "data: [DONE]\n\n";
    return body;
}

OpenAiProvider::Config testOpenAiConfig(const TestServer& server) {
    return OpenAiProvider::Config{ "openai-test", "OpenAI Test",
        server.url(L"/v1/chat/completions"), "gpt-4o-mini" };
}

vector<StreamEvent> runOpenAiRequest(TestServer& server, bool saveCredential = true,
                                     int timeoutMs = 60000, int cancelAfterMs = -1) {
    AiEngine engine;
    engine.registry().registerProvider(make_unique<OpenAiProvider>(testOpenAiConfig(server)));
    if (saveCredential) engine.credentials().save("openai-test", "sk-test-dummy");
    engine.initialize();
    Request r; r.providerId = "openai-test"; r.model = "gpt-4o-mini";
    r.timeoutMs = timeoutMs; r.messages.push_back(ChatMessage{Role::User, "hi"});
    uint64_t id = engine.submit(move(r));
    if (cancelAfterMs >= 0) { Sleep(cancelAfterMs); engine.cancel(id); }
    auto events = collectUntilTerminal(engine, id, 10000);
    engine.shutdown();
    if (saveCredential) engine.credentials().remove("openai-test");
    return events;
}

ErrorInfo terminalError(const vector<StreamEvent>& events) {
    if (!events.empty() && isStreamError(events.back())) {
        const auto* p = static_cast<const StreamEvent::ErrorPayload*>(eventPayload(events.back()));
        if (p) return p->error;
    }
    return {};
}

void testOpenAiRequestConstruction() {
    section("openai: request construction");
    OpenAiProvider prov(OpenAiProvider::Config{ "openai", "OpenAI",
        L"https://api.openai.com/v1/chat/completions", "gpt-4o-mini" });
    CHECK(string(prov.id()) == "openai"); CHECK(prov.requiresApiKey()); CHECK(!prov.knownModels().empty());
    Request r; r.model = "gpt-4o-mini";
    r.messages = { {Role::User, "hello"}, {Role::Assistant, "hi"}, {Role::User, "again" } };
    r.temperature = 0.5f; r.maxTokens = 64;
    HttpRequest http = prov.buildRequest(r, "sk-test-dummy");
    CHECK(http.url == L"https://api.openai.com/v1/chat/completions");
    bool auth = false;
    for (auto& h : http.headers) if (h.name == L"Authorization") auth = h.value == L"Bearer sk-test-dummy";
    CHECK(auth);
    nlohmann::json body = nlohmann::json::parse(http.body);
    CHECK(body["model"] == "gpt-4o-mini"); CHECK(body["stream"] == true);
    CHECK(body["stream_options"]["include_usage"] == true); CHECK(body["messages"].size() == 4);
    CHECK(body["messages"][0]["role"] == "system"); CHECK(body["messages"][1]["role"] == "user");
    CHECK(body["messages"][2]["role"] == "assistant"); CHECK(body["messages"][3]["content"] == "again");
    CHECK(body["temperature"] == 0.5f); CHECK(body["max_tokens"] == 64);
    bool threw = false;
    Request inv = r; inv.model.clear();
    try { prov.buildRequest(inv, "sk-test-dummy"); } catch (const exception&) { threw = true; }
    CHECK(threw); threw = false;
    try { prov.buildRequest(r, ""); } catch (const exception&) { threw = true; }
    CHECK(threw); threw = false;
    threw = false; Request inv2 = r; inv2.model.clear();
    try { prov.buildRequest(inv2, "sk-test-dummy"); } catch (const exception&) { threw = true; }
    CHECK(threw); threw = false;
    threw = false; try { prov.buildRequest(r, ""); } catch (const exception&) { threw = true; }
    CHECK(threw);
}

void testOpenAiStreaming() {
    section("openai: streaming end to end");
    TestServer server(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", openAiStreamBody()), 7, 5);
    CHECK(server.start());
    auto events = runOpenAiRequest(server);
    string streamed; bool started = false; const StreamEvent::CompletedPayload* completed = nullptr;
    for (auto& e : events) {
        if (isStreamStarted(e)) started = true;
        if (isStreamTextDelta(e)) {
            auto* d = static_cast<const StreamEvent::TextDeltaPayload*>(eventPayload(e));
            streamed += d->delta;
        }
        if (isStreamCompleted(e)) {
            auto* d = static_cast<const StreamEvent::CompletedPayload*>(eventPayload(e));
            completed = d;
        }
    }
    CHECK(started); CHECK(completed != nullptr);
    if (completed == nullptr) { auto e = terminalError(events); printf("  streaming error: %s / %s\n", e.userMessage.c_str(), e.detail.c_str()); }
    CHECK(streamed == "Hello, caf\xC3\xA9");
    if (completed != nullptr) {
        CHECK(completed->text == streamed); CHECK(completed->type == CompletionStatus::Type::Completed);
        CHECK(completed->totalTokens == 8); CHECK(completed->providerId == "openai-test");
    }
    CHECK(!terminalError(events).isError());
    server.stop();
}

void testOpenAiHttpErrors() {
    section("openai: HTTP error mapping");
    struct Case { int status; ErrorCategory expected; string body; };
    const Case cases[] = {
        { 401, ErrorCategory::InvalidApiKey, "{\"error\":{\"message\":\"Incorrect API key provided\",\"type\":\"invalid_request_error\",\"code\":\"invalid_api_key\"}}" },
        { 403, ErrorCategory::InvalidApiKey, "{\"error\":{\"message\":\"Forbidden\",\"type\":\"permission_error\"}}" },
        { 404, ErrorCategory::Provider, "{\"error\":{\"message\":\"The model does not exist\",\"type\":\"invalid_request_error\"}}" },
        { 429, ErrorCategory::RateLimit, "{\"error\":{\"message\":\"Rate limit reached\",\"type\":\"requests\"}}" },
        { 429, ErrorCategory::Provider, "{\"error\":{\"message\":\"You exceeded your quota\",\"type\":\"insufficient_quota\"}}" },
        { 500, ErrorCategory::Provider, "{\"error\":{\"message\":\"Server error\"}}" },
    };
    for (auto& c : cases) {
        auto e = OpenAiProvider::mapHttpError(c.status, c.body);
        CHECK(e.category == c.expected);
        CHECK(!e.userMessage.empty());
        CHECK(e.detail.find("HTTP " + to_string(c.status)) != string::npos);
        CHECK(e.detail.find("Incorrect API key") == string::npos);
        CHECK(e.userMessage.find("Incorrect API key") == string::npos);
    }
    TestServer server(TestServer::Mode::Script,
        httpResponse("401 Unauthorized", "application/json",
            "{\"error\":{\"message\":\"bad key\",\"type\":\"invalid_request_error\"}}"));
    CHECK(server.start());
    auto events = runOpenAiRequest(server);
    auto e = terminalError(events);
    CHECK(e.category == ErrorCategory::InvalidApiKey); CHECK(e.httpStatus == 401);
    server.stop();
}

void testOpenAiInvalidResponses() {
    section("openai: invalid responses");
    // 1. Unexpected content type
    { string body = "{\"unexpected\":true}"; TestServer server(TestServer::Mode::Script,
        httpResponse("200 OK", "application/json", body)); CHECK(server.start());
      auto e = terminalError(runOpenAiRequest(server)); CHECK(e.category == ErrorCategory::Provider);
      server.stop(); }
    // 2. Malformed JSON frame
    { string body = "data: {this is not json}\n\n"; TestServer server(TestServer::Mode::Script,
        httpResponse("200 OK", "text/event-stream", body)); CHECK(server.start());
      auto e = terminalError(runOpenAiRequest(server)); CHECK(e.category == ErrorCategory::Provider);
      server.stop(); }
    // 3. Provider error in stream
    { string body = "data: {\"error\":{\"type\":\"server_error\",\"code\":\"internal\"}}\n\n";
      TestServer server(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", body));
      CHECK(server.start()); auto e = terminalError(runOpenAiRequest(server)); CHECK(e.category == ErrorCategory::Provider);
      server.stop(); }
    // 4. Stream ends without [DONE]
    { string body = "data: {\"choices\":[{\"delta\":{\"content\":\"partial\"}}]}\n\n";
      TestServer server(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", body));
      CHECK(server.start()); auto events = runOpenAiRequest(server);
      CHECK(!events.empty()); CHECK(isStreamCompleted(events.back())); server.stop(); }
    // 5. Finish reason accepted as completed
    { string body = "data: {\"choices\":[{\"delta\":{\"content\":\"done\"},\"finish_reason\":\"length\"}]}\n\n";
      TestServer server(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", body));
      CHECK(server.start()); auto events = runOpenAiRequest(server);
      CHECK(!events.empty()); CHECK(isStreamCompleted(events.back())); server.stop(); }
}

void testOpenAiTimeout() {
    section("openai: timeout");
    TestServer server(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", openAiStreamBody()), 60, 1000);
    CHECK(server.start());
    auto e = terminalError(runOpenAiRequest(server, true, 800));
    CHECK(e.category == ErrorCategory::Timeout);
    server.stop();
}

void testOpenAiCancellation() {
    section("openai: cancellation during streaming");
    TestServer server(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", openAiStreamBody()), 20, 120);
    CHECK(server.start());
    auto events = runOpenAiRequest(server, true, 60000, 300);
    CHECK(!events.empty()); CHECK(isStreamCancelled(events.back()));
    server.stop();
}

void testOpenAiMissingCredential() {
    section("openai: missing credential");
    TestServer server(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", openAiStreamBody()));
    CHECK(server.start());
    auto e = terminalError(runOpenAiRequest(server, false));
    CHECK(e.category == ErrorCategory::MissingApiKey);
    server.stop();
}

// Groq provider tests
string groqStreamBody() {
    string body =
        "data: {\"id\":\"g1\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\"},\"finish_reason\":null}],\"x_groq\":{\"id\":\"req_1\"}}\n\n"
        "data: {\"id\":\"g1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"Fast\"}}]}\n\n"
        "data: {\"id\":\"g1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\" and \"}}]}\n\n"
        "data: {\"id\":\"g1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"furious\"}}]}\n\n"
        "data: {\"id\":\"g1\",\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}],\"x_groq\":{\"usage\":{\"prompt_tokens\":10,\"completion_tokens\":4,\"total_tokens\":14}}}\n\n"
        "data: {\"id\":\"g1\",\"choices\":[],\"usage\":{\"prompt_tokens\":10,\"completion_tokens\":4,\"total_tokens\":14}}\n\n"
        "data: [DONE]\n\n";
    return body;
}

OpenAiProvider::Config groqTestConfig(const TestServer& server) {
    return OpenAiProvider::Config{ "groq-test", "Groq Test",
        server.url(L"/openai/v1/chat/completions"), "llama-3.3-70b-versatile" };
}

vector<StreamEvent> runGroqRequest(TestServer& server, bool saveCredential = true,
                                   int timeoutMs = 60000, int cancelAfterMs = -1) {
    AiEngine engine;
    engine.registry().registerProvider(make_unique<GroqProvider>(groqTestConfig(server)));
    if (saveCredential) engine.credentials().save("groq-test", "gsk-groq-dummy");
    engine.initialize();
    Request r; r.providerId = "groq-test"; r.model = "llama-3.3-70b-versatile";
    r.timeoutMs = timeoutMs; r.messages.push_back(ChatMessage{Role::User, "hi"});
    uint64_t id = engine.submit(move(r));
    if (cancelAfterMs >= 0) { Sleep(cancelAfterMs); engine.cancel(id); }
    auto events = collectUntilTerminal(engine, id, 10000);
    engine.shutdown();
    if (saveCredential) engine.credentials().remove("groq-test");
    return events;
}

void testGroqRequestConstruction() {
    section("groq: request construction");
    GroqProvider prov;
    CHECK(string(prov.id()) == "groq"); CHECK(string(prov.displayName()) == "Groq");
    CHECK(prov.requiresApiKey()); CHECK(!prov.knownModels().empty());
    Request r; r.model = "llama-3.3-70b-versatile";
    r.messages = { {Role::User, "hello"}, {Role::Assistant, "hi"}, {Role::User, "again" } };
    r.temperature = 0.3f; r.maxTokens = 32;
    HttpRequest http = prov.buildRequest(r, "gsk-test-dummy");
    CHECK(http.url == L"https://api.groq.com/openai/v1/chat/completions");
    bool auth = false;
    for (auto& h : http.headers) if (h.name == L"Authorization") auth = h.value == L"Bearer gsk-test-dummy";
    CHECK(auth);
    nlohmann::json body = nlohmann::json::parse(http.body);
    CHECK(body["model"] == "llama-3.3-70b-versatile"); CHECK(body["stream"] == true);
    CHECK(body["stream_options"]["include_usage"] == true); CHECK(body["messages"].size() == 4);
    CHECK(body["messages"][0]["role"] == "system"); CHECK(body["messages"][1]["role"] == "user");
    CHECK(body["messages"][2]["role"] == "assistant"); CHECK(body["temperature"] == 0.3f);
    CHECK(body["max_completion_tokens"] == 32); CHECK(!body.contains("max_tokens"));
    CHECK(body["top_p"] == 0.9);
}

void testGroqStreaming() {
    section("groq: streaming end to end");
    TestServer server(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", groqStreamBody()), 11, 5);
    CHECK(server.start());
    auto events = runGroqRequest(server);
    string streamed;
    for (auto& e : events) if (isStreamTextDelta(e)) {
        auto* d = static_cast<const StreamEvent::TextDeltaPayload*>(eventPayload(e));
        streamed += d->delta;
    }
    CHECK(streamed == "Fast and furious");
    string reqText = server.lastRequest();
    string reqLine = reqText.substr(0, reqText.find("\r\n"));
    CHECK(reqLine.find("gsk-groq-dummy") == string::npos);
    CHECK(reqText.find("Authorization: Bearer gsk-groq-dummy") != string::npos);
    server.stop();
}

void testGroqHttpErrors() {
    section("groq: HTTP error mapping");
    GroqProvider prov;
    auto unauth = prov.translateHttpError(401, ""); CHECK(unauth.category == ErrorCategory::InvalidApiKey);
    auto forbidden = prov.translateHttpError(403, ""); CHECK(forbidden.category == ErrorCategory::InvalidApiKey);
    auto notFound = prov.translateHttpError(0, ""); CHECK(notFound.category == ErrorCategory::Provider);
    auto rateLimited = prov.translateHttpError(429, ""); CHECK(rateLimited.category == ErrorCategory::RateLimit);
    CHECK(rateLimited.retryable);
    auto quota = prov.translateHttpError(429, "{\"error\":{\"type\":\"insufficient_quota\"}}");
    CHECK(quota.category == ErrorCategory::Provider);
    auto serverError = prov.translateHttpError(500, ""); CHECK(serverError.category == ErrorCategory::Provider);
    CHECK(serverError.retryable);
    TestServer server(TestServer::Mode::Script,
        httpResponse("401 Unauthorized", "application/json",
            "{\"error\":{\"message\":\"Invalid API Key\",\"type\":\"invalid_request_error\"}}"));
    CHECK(server.start());
    auto events = runGroqRequest(server);
    auto e = terminalError(events);
    CHECK(e.category == ErrorCategory::InvalidApiKey); CHECK(e.httpStatus == 401);
    server.stop();
}

void testGroqProviderSwitching() {
    section("groq: provider switching keeps credentials separate");
    TestServer oaServer(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", openAiStreamBody()));
    TestServer gServer(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", groqStreamBody()));
    CHECK(oaServer.start()); CHECK(gServer.start());
    AiEngine engine;
    engine.registry().registerProvider(make_unique<OpenAiProvider>(
        OpenAiProvider::Config{ "openai-test", "OpenAI Test", oaServer.url(L"/v1/chat/completions"), "gpt-4o-mini" }));
    engine.registry().registerProvider(make_unique<GroqProvider>(groqTestConfig(gServer)));
    CHECK(engine.credentials().save("openai-test", "sk-openai-dummy"));
    CHECK(engine.credentials().save("groq-test", "gsk-groq-dummy"));
    engine.initialize();
    Request first; first.providerId = "openai-test"; first.model = "gpt-4o-mini";
    first.messages.push_back(ChatMessage{Role::User, "hi"});
    uint64_t fId = engine.submit(move(first));
    collectUntilTerminal(engine, fId);
    while (engine.isBusy()) Sleep(5);
    CHECK(oaServer.lastRequest().find("Bearer sk-openai-dummy") != string::npos);
    CHECK(oaServer.lastRequest().find("gsk-groq-dummy") == string::npos);
    Request second; second.providerId = "groq-test"; second.model = "llama-3.3-70b-versatile";
    second.messages.push_back(ChatMessage{Role::User, "hi"});
    uint64_t sId = engine.submit(move(second));
    collectUntilTerminal(engine, sId);
    CHECK(gServer.lastRequest().find("Bearer gsk-groq-dummy") != string::npos);
    CHECK(gServer.lastRequest().find("sk-openai-dummy") == string::npos);
    engine.shutdown();
    engine.credentials().remove("openai-test");
    engine.credentials().remove("groq-test");
    oaServer.stop(); gServer.stop();
}

void testGroqCancellation() {
    section("groq: cancellation during streaming");
    TestServer server(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", groqStreamBody()), 20, 120);
    CHECK(server.start());
    auto events = runGroqRequest(server, true, 60000, 300);
    CHECK(!events.empty()); CHECK(isStreamCancelled(events.back()));
    server.stop();
}

void testGroqTimeout() {
    section("groq: timeout");
    TestServer server(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", groqStreamBody()), 60, 1000);
    CHECK(server.start());
    auto e = terminalError(runGroqRequest(server, true, 800));
    CHECK(e.category == ErrorCategory::Timeout);
    server.stop();
}

void testGroqMissingCredential() {
    section("groq: missing credential");
    TestServer server(TestServer::Mode::Script, httpResponse("200 OK", "text/event-stream", groqStreamBody()));
    CHECK(server.start());
    auto e = terminalError(runGroqRequest(server, false));
    CHECK(e.category == ErrorCategory::MissingApiKey);
    server.stop();
}

// DeepSeek stream
string deepSeekStreamBody() {
    string body =
        "data: {\"id\":\"d1\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\"},\"finish_reason\":null}],\"usage\":null}\n\n"
        "data: {\"id\":\"d1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"Deep\"},\"finish_reason\":null}],\"usage\":null}\n\n"
        "data: {\"id\":\"d1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"ad\"},\"finish_reason\":null}],\"usage\":null}\n\n"
        "data: [DONE]\n\n";
    return body;
}

// Conversation management (Phase 8)
void testConversationManager() {
    section("conversations: CRUD, active selection, persistence");
    std::vector<nlohmann::json> snapshots;
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "",
        [&](const nlohmann::json& conversations, const std::string&) {
            snapshots.push_back(conversations);
            return true;
        });
    CHECK(mgr.isInitialized());
    CHECK(mgr.conversations().size() == 1);
    CHECK(!mgr.activeConversationId().empty());

    std::string createdId;
    std::string error;
    CHECK(mgr.createConversation("Work", "p1", "openai", "gpt-4o-mini", &createdId, &error));
    CHECK(!createdId.empty());
    CHECK(mgr.conversations().size() == 2);
    CHECK(mgr.setActiveConversation(createdId, &error));
    CHECK(mgr.activeConversationId() == createdId);
    CHECK(mgr.renameConversation(createdId, "Work Renamed", &error));
    auto found = mgr.find(createdId);
    CHECK(found.has_value());
    CHECK(found && found->title == "Work Renamed");
    CHECK(mgr.searchConversations("Renamed").size() == 1);

    const nlohmann::json persisted = mgr.conversationsJson();
    ConversationManager restored;
    restored.initialize(persisted, createdId, nullptr);
    CHECK(restored.conversations().size() == 2);
    CHECK(restored.activeConversationId() == createdId);
    auto restoredFound = restored.find(createdId);
    CHECK(restoredFound.has_value() && restoredFound->title == "Work Renamed");

    CHECK(mgr.clearConversation(createdId, &error));
    CHECK(mgr.deleteConversation(createdId, &error));
    CHECK(mgr.conversations().size() == 1);
    const auto remaining = mgr.conversations();
    const std::string onlyId = remaining.front().id;
    CHECK(!mgr.deleteConversation(onlyId, &error));
    CHECK(!snapshots.empty());
}

// Conversation messages, ordering, isolation and title derivation (Phase 8D)
void testConversationMessages() {
    section("conversations: messages, ordering, auto title, isolation");
    std::vector<nlohmann::json> snapshots;
    std::string persistedActive;
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "",
        [&](const nlohmann::json& conversations, const std::string& activeId) {
            snapshots.push_back(conversations);
            persistedActive = activeId;
            return true;
        });

    const std::string defaultId = mgr.activeConversationId();
    CHECK(!defaultId.empty());

    std::string secondId, error;
    CHECK(mgr.createConversation("", "profile-a", "groq", "llama-3.3-70b", &secondId, &error));
    CHECK(mgr.activeConversationId() == secondId);

    CHECK(mgr.appendMessage(secondId, ChatMessage{Role::User, "Explain the moon landing"}, &error));
    CHECK(mgr.appendMessage(secondId, ChatMessage{Role::Assistant, "Apollo 11 in 1969."}, &error));

    auto second = mgr.find(secondId);
    CHECK(second.has_value());
    CHECK(second && second->messages.size() == 2);
    CHECK(second && second->messages[0].role == Role::User);
    CHECK(second && second->messages[0].content == "Explain the moon landing");
    CHECK(second && second->messages[1].role == Role::Assistant);
    CHECK(second && second->messages[1].content == "Apollo 11 in 1969.");
    CHECK(second && second->updatedAt >= second->createdAt);
    // The first user message derived the title.
    CHECK(second && second->title == "Explain the moon landing");

    // Isolation: the other conversation keeps its own (empty) history.
    auto defaultConv = mgr.find(defaultId);
    CHECK(defaultConv.has_value() && defaultConv->messages.empty());

    // Unknown conversation id is a clean error, not a crash.
    error.clear();
    CHECK(!mgr.appendMessage("does-not-exist", ChatMessage{Role::User, "x"}, &error));
    CHECK(!error.empty());

    // Restart recovery: roles, order and associations survive a JSON round trip.
    ConversationManager restored;
    restored.initialize(mgr.conversationsJson(), secondId, nullptr);
    auto restoredSecond = restored.find(secondId);
    CHECK(restoredSecond.has_value());
    CHECK(restoredSecond && restoredSecond->messages.size() == 2);
    CHECK(restoredSecond && restoredSecond->messages[0].role == Role::User);
    CHECK(restoredSecond && restoredSecond->messages[1].role == Role::Assistant);
    CHECK(restoredSecond && restoredSecond->messages[1].content == "Apollo 11 in 1969.");
    CHECK(restoredSecond && restoredSecond->profileId == "profile-a");
    CHECK(restoredSecond && restoredSecond->providerId == "groq");
    CHECK(restoredSecond && restoredSecond->modelId == "llama-3.3-70b");
    CHECK(restored.activeConversationId() == secondId);
    CHECK(!snapshots.empty());
    CHECK(persistedActive == secondId);
}

// Streaming persistence: many deltas, exactly one stored assistant message.
void testConversationStreamingPersistence() {
    section("conversations: streaming persists one assistant message");
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "", nullptr);
    const std::string id = mgr.activeConversationId();
    std::string error;
    CHECK(mgr.appendMessage(id, ChatMessage{Role::User, "Count to three"}, &error));

    // The UI accumulates deltas in memory only.
    std::string accumulated;
    for (const char* delta : {"one ", "two ", "three"}) {
        accumulated += delta;
    }
    CHECK(mgr.appendMessage(id, ChatMessage{Role::Assistant, accumulated}, &error));

    auto conv = mgr.find(id);
    CHECK(conv.has_value());
    CHECK(conv && conv->messages.size() == 2);
    CHECK(conv && conv->messages[1].content == "one two three");

    // A failed/cancelled request is recorded as a system notice, never as a
    // successful assistant answer.
    CHECK(mgr.appendMessage(id, ChatMessage{Role::System, "Request cancelled."}, &error));
    conv = mgr.find(id);
    CHECK(conv && conv->messages.size() == 3);
    CHECK(conv && conv->messages[2].role == Role::System);
}

// Persistence failures must roll back and report an error.
void testConversationPersistenceFailure() {
    section("conversations: persistence failure rolls back");
    bool allow = true;
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "",
        [&](const nlohmann::json&, const std::string&) { return allow; });
    const std::string id = mgr.activeConversationId();
    std::string error;

    allow = false;
    CHECK(!mgr.appendMessage(id, ChatMessage{Role::User, "will not stick"}, &error));
    CHECK(!error.empty());
    auto conv = mgr.find(id);
    CHECK(conv.has_value() && conv->messages.empty());

    allow = true;
    CHECK(mgr.appendMessage(id, ChatMessage{Role::User, "sticks"}, &error));
    conv = mgr.find(id);
    CHECK(conv && conv->messages.size() == 1);
    CHECK(conv && conv->messages[0].content == "sticks");
}

// Search by title and by message content.
void testConversationSearch() {
    section("conversations: title and content search");
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "", nullptr);
    std::string id, error;
    CHECK(mgr.createConversation("Gardening notes", "", "", "", &id, &error));
    CHECK(mgr.appendMessage(id, ChatMessage{Role::User, "How do I prune roses?"}, &error));
    CHECK(mgr.appendMessage(id, ChatMessage{Role::Assistant, "Cut above an outward-facing bud."}, &error));

    CHECK(mgr.searchConversations("Gardening").size() == 1);
    CHECK(mgr.searchConversations("roses").empty());            // titles only
    CHECK(mgr.searchConversations("roses", false).size() == 1); // message content
    CHECK(mgr.searchConversations("outward-facing", false).size() == 1);
    CHECK(mgr.searchConversations("absent-term", false).empty());
    CHECK(mgr.searchConversations("GARDENING").size() == 1);    // case-insensitive
}

// Summaries, duplicate ids and invalid active id recovery.
void testConversationSummaries() {
    section("conversations: summaries, duplicate ids, active fallback");
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "", nullptr);
    const std::string defaultId = mgr.activeConversationId();
    std::string error;
    CHECK(mgr.appendMessage(defaultId, ChatMessage{Role::User, "Hello there"}, &error));

    auto sums = mgr.summaries();
    CHECK(sums.size() == 1);
    CHECK(!sums.empty() && sums[0].id == defaultId);
    CHECK(!sums.empty() && sums[0].messageCount == 1);
    CHECK(!sums.empty() && sums[0].title == "Hello there");
    CHECK(!sums.empty() && sums[0].isDefault);

    nlohmann::json dup = nlohmann::json::array();
    nlohmann::json entry;
    entry["id"] = "conv-dup";
    entry["title"] = "First";
    dup.push_back(entry);
    entry["title"] = "Second";
    dup.push_back(entry);

    ConversationManager dedup;
    dedup.initialize(dup, "conv-dup", nullptr);
    const auto list = dedup.conversations();
    CHECK(list.size() == 1);
    CHECK(!list.empty() && list[0].title == "First");
    CHECK(dedup.activeConversationId() == "conv-dup");

    ConversationManager fallback;
    fallback.initialize(dup, "missing-id", nullptr);
    CHECK(fallback.activeConversationId() == "conv-dup");
}

// Deleting the active conversation selects a safe replacement.
void testConversationDeleteActive() {
    section("conversations: deleting active selects a replacement");
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "", nullptr);
    std::string secondId, error;
    CHECK(mgr.createConversation("Second", "", "", "", &secondId, &error));
    CHECK(mgr.activeConversationId() == secondId);
    CHECK(mgr.deleteConversation(secondId, &error));
    CHECK(mgr.activeConversationId() != secondId);
    CHECK(mgr.conversations().size() == 1);
}

// All seven providers register in the shared registry (no network).
void testSevenProviderRegistration() {
    section("providers: all seven register in the shared registry");
    ProviderRegistry registry;
    registry.registerProvider(std::make_unique<OpenAiProvider>());
    registry.registerProvider(std::make_unique<GroqProvider>());
    registry.registerProvider(std::make_unique<DeepSeekProvider>());
    registry.registerProvider(std::make_unique<ZaiProvider>());
    registry.registerProvider(std::make_unique<AnthropicProvider>());
    registry.registerProvider(std::make_unique<GeminiProvider>());
    registry.registerProvider(std::make_unique<OllamaProvider>());
    CHECK(registry.size() == 7);
    CHECK(registry.find("openai") != nullptr);
    CHECK(registry.find("groq") != nullptr);
    CHECK(registry.find("deepseek") != nullptr);
    CHECK(registry.find("zai") != nullptr);
    CHECK(registry.find("anthropic") != nullptr);
    CHECK(registry.find("gemini") != nullptr);
    CHECK(registry.find("ollama") != nullptr);
    CHECK(registry.find("unknown-provider") == nullptr);
    CHECK(registry.defaultProvider() != nullptr);
}

// Conversation export (Phase 8E)
std::string readFileBytes(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(file)),
                       std::istreambuf_iterator<char>());
}

bool isValidUtf8(const std::string& text)
{
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        size_t extra = 0;
        if (c < 0x80) extra = 0;
        else if ((c & 0xE0) == 0xC0) extra = 1;
        else if ((c & 0xF0) == 0xE0) extra = 2;
        else if ((c & 0xF8) == 0xF0) extra = 3;
        else return false;
        if (i + extra >= text.size()) return false;
        for (size_t k = 1; k <= extra; ++k) {
            if ((static_cast<unsigned char>(text[i + k]) & 0xC0) != 0x80) return false;
        }
        i += extra + 1;
    }
    return true;
}

Conversation makeExportConversation()
{
    Conversation conv;
    conv.id = "conv-export-1";
    conv.title = "Export test";
    conv.profileId = "builtin-general";
    conv.providerId = "openai";
    conv.modelId = "gpt-4o-mini";
    conv.createdAt = 1700000000000ULL;
    conv.updatedAt = 1700000100000ULL;
    conv.messages.push_back(ChatMessage{Role::User, "Hello"});
    conv.messages.push_back(ChatMessage{Role::Assistant, "Hi **there**"});
    conv.messages.push_back(ChatMessage{Role::System, "Request failed."});
    return conv;
}

void testConversationExport() {
    section("export: markdown content, roles, ordering, metadata");
    const Conversation conv = makeExportConversation();
    const std::string markdown = ConversationExporter::toMarkdown(conv, "General");
    CHECK(markdown.find("# Export test") != std::string::npos);
    CHECK(markdown.find("conv-export-1") != std::string::npos);
    CHECK(markdown.find("2023-11-14 22:13:20 UTC") != std::string::npos);
    CHECK(markdown.find("2023-11-14 22:15:00 UTC") != std::string::npos);
    CHECK(markdown.find("General") != std::string::npos);
    CHECK(markdown.find("openai") != std::string::npos);
    CHECK(markdown.find("gpt-4o-mini") != std::string::npos);
    CHECK(markdown.find("## User") != std::string::npos);
    CHECK(markdown.find("## Assistant") != std::string::npos);
    CHECK(markdown.find("## System") != std::string::npos);
    const size_t userPos = markdown.find("## User");
    const size_t assistantPos = markdown.find("## Assistant");
    const size_t systemPos = markdown.find("## System");
    CHECK(userPos < assistantPos);
    CHECK(assistantPos < systemPos);
    CHECK(markdown.find("Hello") < markdown.find("Hi **there**"));
    CHECK(markdown.find("Hi **there**") < markdown.find("Request failed."));
    // Without a profile name the profile id is shown.
    CHECK(ConversationExporter::toMarkdown(conv).find("builtin-general") != std::string::npos);

    section("export: unicode, newlines and markdown special characters");
    Conversation unicode;
    unicode.id = "conv-unicode";
    unicode.title = "Résumé ✓ 日本語";
    unicode.messages.push_back(ChatMessage{
        Role::User, "Line one\nLine two\n\n# not a heading? *stars* `code`"});
    const std::string unicodeMd = ConversationExporter::toMarkdown(unicode);
    CHECK(unicodeMd.find("Résumé ✓ 日本語") != std::string::npos);
    CHECK(unicodeMd.find("Line one\nLine two\n\n# not a heading? *stars* `code`") != std::string::npos);
    CHECK(isValidUtf8(unicodeMd));

    section("export: empty conversation and empty message");
    Conversation empty;
    empty.id = "conv-empty";
    empty.title = "Empty conversation";
    const std::string emptyMd = ConversationExporter::toMarkdown(empty);
    CHECK(emptyMd.find("# Empty conversation") != std::string::npos);
    CHECK(emptyMd.find("no messages") != std::string::npos);
    Conversation emptyMessage;
    emptyMessage.id = "conv-empty-message";
    emptyMessage.title = "Empty message";
    emptyMessage.messages.push_back(ChatMessage{Role::User, ""});
    CHECK(ConversationExporter::toMarkdown(emptyMessage).find("(empty message)") != std::string::npos);

    section("export: long conversation");
    Conversation longConversation;
    longConversation.id = "conv-long";
    longConversation.title = "Long";
    for (int i = 0; i < 500; ++i) {
        longConversation.messages.push_back(ChatMessage{
            (i % 2 == 0) ? Role::User : Role::Assistant,
            "Message " + std::to_string(i)});
    }
    const std::string longMd = ConversationExporter::toMarkdown(longConversation);
    CHECK(longMd.find("Message 0") != std::string::npos);
    CHECK(longMd.find("Message 499") != std::string::npos);
    CHECK(longMd.size() > 5000);

    section("export: file writing, UTF-8 round trip, failures");
    const std::filesystem::path dir = std::filesystem::temp_directory_path() /
        ("answered_export_tests_" + std::to_string(::GetCurrentProcessId()));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string dirUtf8 = answered::to_utf8(dir.wstring());

    std::string error;
    const std::string filePath = dirUtf8 + "\\conversation.md";
    CHECK(ConversationExporter::writeMarkdownFile(markdown, filePath, &error));
    CHECK(error.empty());
    const std::string readBack = readFileBytes(dir / L"conversation.md");
    CHECK(readBack == markdown);
    CHECK(isValidUtf8(readBack));

    // Unicode destination path.
    const std::filesystem::path unicodePath = dir / L"Résumé ✓.md";
    CHECK(ConversationExporter::writeMarkdownFile(
        unicodeMd, answered::to_utf8(unicodePath.wstring()), &error));
    CHECK(readFileBytes(unicodePath) == unicodeMd);

    // Convenience wrapper.
    CHECK(ConversationExporter::exportConversation(
        conv, dirUtf8 + "\\convenience.md", "General", &error));

    // Invalid destination: missing parent directory.
    error.clear();
    CHECK(!ConversationExporter::writeMarkdownFile(
        markdown, dirUtf8 + "\\missing\\sub\\file.md", &error));
    CHECK(!error.empty());

    // Destination is a directory.
    error.clear();
    CHECK(!ConversationExporter::writeMarkdownFile(markdown, dirUtf8, &error));
    CHECK(!error.empty());

    // Empty path.
    error.clear();
    CHECK(!ConversationExporter::writeMarkdownFile(markdown, "", &error));

    // Write failure: invalid file name characters.
    error.clear();
    CHECK(!ConversationExporter::writeMarkdownFile(
        markdown, dirUtf8 + "\\bad<>name.md", &error));
    CHECK(!error.empty());

    std::filesystem::remove_all(dir);

    section("export: filename sanitization");
    CHECK(ConversationExporter::safeFilenameStem("a<b>c:d\"e/f\\g|h?i*j") == "a_b_c_d_e_f_g_h_i_j");
    CHECK(ConversationExporter::safeFilenameStem("CON") == "_CON");
    CHECK(ConversationExporter::safeFilenameStem("con.txt") == "_con.txt");
    CHECK(ConversationExporter::safeFilenameStem("") == "conversation");
    CHECK(ConversationExporter::safeFilenameStem("   ") == "conversation");
    CHECK(ConversationExporter::safeFilenameStem("trailing...") == "trailing");
    CHECK(ConversationExporter::safeFilenameStem("Résumé ✓") == "Résumé ✓");
    CHECK(ConversationExporter::safeFilenameStem(std::string(200, 'x')).size() <= 80);
    CHECK(ConversationExporter::safeFilenameStem("line\nbreak") == "line break");

    section("export: read-only and conversation isolation");
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "", nullptr);
    const std::string firstId = mgr.activeConversationId();
    std::string secondId, mgrError;
    CHECK(mgr.createConversation("Second", "", "", "", &secondId, &mgrError));
    CHECK(mgr.appendMessage(firstId, ChatMessage{Role::User, "first only"}, &mgrError));
    CHECK(mgr.appendMessage(secondId, ChatMessage{Role::User, "second only"}, &mgrError));
    const nlohmann::json before = mgr.conversationsJson();
    const auto first = mgr.find(firstId);
    CHECK(first.has_value());
    const std::string exported = ConversationExporter::toMarkdown(*first);
    CHECK(exported.find("first only") != std::string::npos);
    CHECK(exported.find("second only") == std::string::npos);
    CHECK(mgr.conversationsJson() == before);
}

// ---------------------------------------------------------------------------
// Phase 9E: productivity features (pin/archive, summaries, per-conversation
// AI selection, engine usage tracking). Existing sections are unchanged.
// ---------------------------------------------------------------------------

void testPinArchiveFlags() {
    section("phase9e: pin/archive conversation flags");
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "", nullptr);
    const std::string id = mgr.activeConversationId();
    std::string err;
    CHECK(!mgr.summaries().empty());
    CHECK(!mgr.summaries()[0].pinned);
    CHECK(mgr.setPinned(id, true, &err));
    CHECK(mgr.summaries()[0].pinned);
    CHECK(mgr.setArchived(id, true, &err));
    CHECK(mgr.summaries()[0].archived);

    // JSON round trip preserves the flags.
    const nlohmann::json stored = mgr.conversationsJson();
    ConversationManager restored;
    restored.initialize(stored, id, nullptr);
    CHECK(restored.summaries()[0].pinned);
    CHECK(restored.summaries()[0].archived);
    CHECK(restored.setPinned(id, false, &err));
    CHECK(!restored.summaries()[0].pinned);

    // Unknown id fails cleanly.
    CHECK(!restored.setPinned("nope", true, &err));
    CHECK(!err.empty());
}

void testSummaryApi() {
    section("phase9e: rolling summary storage");
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "", nullptr);
    const std::string id = mgr.activeConversationId();
    CHECK(mgr.getSummary(id).empty());
    CHECK(mgr.setSummary(id, "SUMMARY_MARKER"));
    CHECK(mgr.getSummary(id) == "SUMMARY_MARKER");
    const auto withText = mgr.summariesWithText();
    CHECK(withText.size() == 1);
    CHECK(withText[0].second == "SUMMARY_MARKER");
    CHECK(mgr.deleteSummary(id));
    CHECK(mgr.getSummary(id).empty());
    CHECK(!mgr.deleteSummary(id));
}

void testConversationAiSelection() {
    section("phase9e: per-conversation AI selection");
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "", nullptr);
    const std::string id = mgr.activeConversationId();
    std::string err;
    CHECK(mgr.setConversationAi(id, "profile-a", "openai", "gpt-4o-mini", &err));
    auto conv = mgr.find(id);
    CHECK(conv.has_value());
    if (conv) {
        CHECK(conv->profileId == "profile-a");
        CHECK(conv->providerId == "openai");
        CHECK(conv->modelId == "gpt-4o-mini");
    }
    // Empty arguments leave fields unchanged.
    CHECK(mgr.setConversationAi(id, "", "groq", "", &err));
    conv = mgr.find(id);
    if (conv) {
        CHECK(conv->profileId == "profile-a");
        CHECK(conv->providerId == "groq");
        CHECK(conv->modelId == "gpt-4o-mini");
    }
    CHECK(!mgr.setConversationAi("missing", "", "", "", &err));
}

void testEngineLastUsage() {
    section("phase9e: engine last usage tracking");
    AiEngine engine; CHECK(engine.initialize());
    CHECK(engine.lastUsage().totalTokens == 0);
    MockProvider::Options o; o.totalTokens = 42;
    engine.registry().registerProvider(make_unique<MockProvider>(o, "mock"));
    Request r; r.providerId = "mock"; r.model = "mock-1";
    r.messages.push_back(ChatMessage{Role::User, "hi"});
    const uint64_t id = engine.submit(move(r)); CHECK(id != 0);
    collectUntilTerminal(engine, id);
    Sleep(50);
    CHECK(engine.lastUsage().totalTokens == 42);
    engine.shutdown();
}

// ---------------------------------------------------------------------------
// Phase 9E-Fix: context budget planning (F1/F2), immediate pin ordering (F3)
// and per-conversation AI persistence. The plan is the single source of truth
// shared by the preview and the outgoing request.
// ---------------------------------------------------------------------------

void testContextPlanBudget() {
    section("phase9e-fix: context plan budget");
    ContextBudget budget;
    budget.setMaxInput(1000);
    budget.setMaxOutput(500);
    budget.setReserve(true, 200); // available input = 800

    // Within budget: every layer fits untruncated.
    {
        auto plan = ContextBuilder::plan("SYS", "PROMPT", "DOCS", "PERS", 10, "SUMM", budget);
        CHECK(plan.inputBudget == 1000);
        CHECK(plan.outputReserve == 200);
        CHECK(!plan.promptExceedsBudget);
        CHECK(plan.systemInstructions == "SYS");
        CHECK(plan.userPrompt == "PROMPT");
        CHECK(plan.personalizationIncluded);
        CHECK(plan.attachmentsIncluded);
        CHECK(plan.summaryIncluded);
        CHECK(!plan.personalizationTruncated);
        CHECK(!plan.attachmentsTruncated);
        CHECK(!plan.summaryTruncated);
        CHECK(!plan.historyOmitted);
        CHECK(plan.usedChars <= 800);
    }

    // Over budget: deterministic priority (personalization, attachments,
    // summary). Earlier layers are kept, later ones truncated or omitted.
    {
        const std::string personalization(300, 'p');
        const std::string attachments(600, 'a');
        const std::string summary(100, 's');
        auto plan = ContextBuilder::plan("SYS", "PROMPT", attachments,
                                         personalization, 100, summary, budget);
        CHECK(plan.personalizationIncluded);
        CHECK(plan.personalization.size() == personalization.size());
        CHECK(!plan.personalizationTruncated);
        CHECK(plan.attachmentsIncluded);
        CHECK(plan.attachmentsTruncated);
        CHECK(plan.attachments.size() < attachments.size());
        CHECK(!plan.summaryIncluded);
        CHECK(plan.historyOmitted);
        CHECK(!plan.result.excludedSources.empty());
        CHECK(plan.usedChars <= 800);
    }

    // Output-token reservation reduces how much content fits.
    {
        ContextBudget noReserve;
        noReserve.setMaxInput(1000);
        noReserve.setMaxOutput(500);
        noReserve.setReserve(false, 0);
        const std::string attachments(900, 'a');
        auto withReserve = ContextBuilder::plan("S", "P", attachments, "", 0, "", budget);
        auto withoutReserve = ContextBuilder::plan("S", "P", attachments, "", 0, "", noReserve);
        CHECK(withReserve.attachmentsTruncated);
        CHECK(!withoutReserve.attachmentsTruncated);
        CHECK(withoutReserve.outputReserve == 0);
        CHECK(withReserve.usedChars <= 800);
        CHECK(withoutReserve.usedChars <= 1000);
    }

    // UTF-8 boundary: truncation never splits a multi-byte character.
    {
        std::string personalization;
        for (int i = 0; i < 500; ++i) {
            personalization += "\xC3\xA9"; // U+00E9, two bytes
        }
        auto plan = ContextBuilder::plan("S", "P", "", personalization, 0, "", budget);
        CHECK(plan.personalizationIncluded);
        CHECK(plan.personalizationTruncated);
        // The notice is ASCII; the truncated body must have an even byte
        // count because every character is two bytes.
        CHECK(plan.personalization.size() >= 3);
        CHECK((plan.personalization.size() - 3) % 2 == 0);
        CHECK(plan.personalization.size() <= 798);
    }

    // The current prompt is preserved in full even when it exceeds the
    // budget on its own; the condition is reported, not silently truncated.
    {
        ContextBudget tiny;
        tiny.setMaxInput(10);
        tiny.setMaxOutput(5);
        tiny.setReserve(true, 0);
        const std::string prompt = "HELLO_WORLD_PROMPT_MARKER";
        auto plan = ContextBuilder::plan("SYS", prompt, "DOCS", "PERS", 10, "SUMM", tiny);
        CHECK(plan.userPrompt == prompt);
        CHECK(plan.promptExceedsBudget);
        CHECK(!plan.personalizationIncluded);
        CHECK(!plan.attachmentsIncluded);
        CHECK(!plan.summaryIncluded);
        CHECK(!plan.result.validationErrors.empty());
    }

    // Disabled layers (empty inputs) are absent.
    {
        auto plan = ContextBuilder::plan("SYS", "PROMPT", "", "", 0, "", budget);
        CHECK(!plan.personalizationIncluded);
        CHECK(!plan.attachmentsIncluded);
        CHECK(!plan.summaryIncluded);
        CHECK(!plan.historyOmitted);
        CHECK(plan.result.excludedSources.empty());
    }

    // build() and plan() agree (single source of truth) and plans are
    // deterministic for identical inputs.
    {
        auto plan1 = ContextBuilder::plan("SYS", "PROMPT", "DOCS", "PERS", 10, "SUMM", budget);
        auto plan2 = ContextBuilder::plan("SYS", "PROMPT", "DOCS", "PERS", 10, "SUMM", budget);
        CHECK(plan1.result.assembled == plan2.result.assembled);
        CHECK(plan1.personalization == plan2.personalization);
        CHECK(plan1.attachments == plan2.attachments);
        CHECK(plan1.summary == plan2.summary);
        const std::string built = ContextBuilder::build(
            "SYS", "PROMPT", "DOCS", "PERS", 10, "SUMM", budget).assembled;
        CHECK(built == plan1.result.assembled);
        CHECK(built.find(plan1.personalization) != std::string::npos);
        CHECK(built.find(plan1.attachments) != std::string::npos);
        CHECK(built.find(plan1.summary) != std::string::npos);
    }
}

void testPinArchiveImmediateOrdering() {
    section("phase9e-fix: immediate pin ordering and reload");
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "", nullptr);
    std::string id2, id3, err;
    CHECK(mgr.createConversation("Second", "", "", "", &id2, &err));
    CHECK(mgr.createConversation("Third", "", "", "", &id3, &err));

    auto ids = [&mgr]() {
        std::vector<std::string> out;
        for (const auto& summary : mgr.summaries()) {
            out.push_back(summary.id);
        }
        return out;
    };
    auto summaryOf = [&mgr](const std::string& id) -> std::optional<ConversationSummary> {
        for (const auto& summary : mgr.summaries()) {
            if (summary.id == id) {
                return summary;
            }
        }
        return std::nullopt;
    };

    const std::vector<std::string> original = ids();
    CHECK(original.size() == 3);
    const std::string third = original.back();
    CHECK(mgr.setPinned(third, true, &err));
    CHECK(ids().front() == third);   // reordered immediately
    CHECK(ids().size() == 3);        // no duplicates or losses
    CHECK(mgr.setPinned(third, false, &err));
    CHECK(ids() == original);       // original order restored

    CHECK(mgr.setArchived(third, true, &err));
    const auto archived = summaryOf(third);
    CHECK(archived.has_value());
    if (archived) {
        CHECK(archived->archived);
    }
    CHECK(ids().size() == 3);        // still stored; hiding is a UI filter

    // Reload from persisted JSON: pinned-first order restored.
    CHECK(mgr.setPinned(id2, true, &err));
    ConversationManager reloaded;
    reloaded.initialize(mgr.conversationsJson(), mgr.activeConversationId(), nullptr);
    CHECK(reloaded.summaries().size() == 3);
    CHECK(reloaded.summaries().front().id == id2);
    CHECK(reloaded.summaries().front().pinned);
}

void testConversationAiPersistence() {
    section("phase9e-fix: per-conversation AI fields survive reload");
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "", nullptr);
    const std::string id = mgr.activeConversationId();
    std::string err;
    CHECK(mgr.setConversationAi(id, "profile-x", "anthropic", "claude-test", &err));
    ConversationManager reloaded;
    reloaded.initialize(mgr.conversationsJson(), id, nullptr);
    const auto conversation = reloaded.find(id);
    CHECK(conversation.has_value());
    if (conversation) {
        CHECK(conversation->profileId == "profile-x");
        CHECK(conversation->providerId == "anthropic");
        CHECK(conversation->modelId == "claude-test");
    }
}

// ---------------------------------------------------------------------------
// Phase 9F-B: ConfigManager schema, validation, atomic save and recovery,
// plus AiProfileManager coverage. All file operations use temporary
// directories, never the user's real settings directory.
// ---------------------------------------------------------------------------

std::wstring makeTempSettingsDir(const wchar_t* name) {
    wchar_t base[MAX_PATH]{};
    const DWORD len = GetTempPathW(MAX_PATH, base);
    std::wstring dir(base, len);
    dir += std::wstring(L"answered_test_") + name + L"_" +
        std::to_wstring(GetCurrentProcessId());
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}

void writeTextFile(const std::wstring& path, const std::string& content) {
    std::ofstream out(answered::to_utf8(path), std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string readTextFile(const std::wstring& path) {
    std::ifstream in(answered::to_utf8(path), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

void testConfigManagerFresh() {
    section("phase9fb: config fresh file");
    const std::wstring dir = makeTempSettingsDir(L"fresh");
    ConfigManager config;
    CHECK(config.initializeAt(dir));
    CHECK(config.loadedSchemaVersion() == ConfigManager::kCurrentSchemaVersion);
    CHECK(config.getSetting(L"theme", L"") == L"dark");
    const std::string saved = readTextFile(dir + L"\\settings.json");
    CHECK(!saved.empty());
    const nlohmann::json json = nlohmann::json::parse(saved);
    CHECK(json["schema_version"] == ConfigManager::kCurrentSchemaVersion);
    std::filesystem::remove_all(dir);
}

void testConfigManagerUnversionedMigration() {
    section("phase9fb: unversioned settings migrate");
    const std::wstring dir = makeTempSettingsDir(L"unversioned");
    writeTextFile(dir + L"\\settings.json",
        "{\"theme\":\"light\",\"ui_scale\":1.25,\"ai_model\":\"m-1\","
        "\"window_width\":1600}");
    ConfigManager config;
    CHECK(config.initializeAt(dir));
    CHECK(config.loadedSchemaVersion() == 0);
    CHECK(config.getSetting(L"theme", L"") == L"light");
    CHECK(config.getSetting(L"window_width", L"") == L"1600");
    nlohmann::json json = nlohmann::json::parse(readTextFile(dir + L"\\settings.json"));
    CHECK(json["schema_version"] == ConfigManager::kCurrentSchemaVersion);
    CHECK(json["theme"] == "light");
    CHECK(json["ai_model"] == "m-1");

    // Idempotent: a second load of the migrated file changes nothing.
    const std::string afterFirst = readTextFile(dir + L"\\settings.json");
    ConfigManager second;
    CHECK(second.initializeAt(dir));
    CHECK(second.loadedSchemaVersion() == ConfigManager::kCurrentSchemaVersion);
    CHECK(readTextFile(dir + L"\\settings.json") == afterFirst);
    std::filesystem::remove_all(dir);
}

void testConfigManagerValidation() {
    section("phase9fb: field-level validation");
    const std::wstring dir = makeTempSettingsDir(L"validation");
    writeTextFile(dir + L"\\settings.json",
        "{\"schema_version\":2,\"ui_scale\":99.0,\"window_width\":\"abc\","
        "\"window_height\":-5,\"theme\":\"purple\",\"dpi_awareness\":999,"
        "\"assistant_opacity\":-2.0,\"ai_model\":\"keep-me\","
        "\"personalization_max_chars\":1}");
    ConfigManager config;
    CHECK(config.initializeAt(dir));
    const SettingsData settings = config.getSettings();
    CHECK(settings.m_uiScale == 2.0f);
    CHECK(settings.m_windowWidth == 1280);
    CHECK(settings.m_windowHeight == 240);
    CHECK(settings.m_theme == L"dark");
    CHECK(settings.m_dpiAwareness == DPIAwareness::PerMonitorDPIAware);
    CHECK(settings.m_assistantOpacity == 0.3f);
    CHECK(settings.m_aiModel == L"keep-me");
    CHECK(settings.m_personalizationMaxChars == 8000);
    CHECK(!config.repairedFields().empty());
    std::filesystem::remove_all(dir);
}

void testConfigManagerPreservesUnknownFields() {
    section("phase9fb: unknown fields preserved");
    const std::wstring dir = makeTempSettingsDir(L"unknown");
    writeTextFile(dir + L"\\settings.json",
        "{\"schema_version\":2,\"theme\":\"dark\",\"future_feature\":{\"a\":1},"
        "\"another_key\":[1,2,3]}");
    ConfigManager config;
    CHECK(config.initializeAt(dir));
    config.setSetting(L"theme", L"light");
    const nlohmann::json json = nlohmann::json::parse(readTextFile(dir + L"\\settings.json"));
    CHECK(json["theme"] == "light");
    CHECK(json.contains("future_feature"));
    CHECK(json["future_feature"]["a"] == 1);
    CHECK(json["another_key"].size() == 3);
    std::filesystem::remove_all(dir);
}

void testConfigManagerFutureSchema() {
    section("phase9fb: future schema preserved");
    const std::wstring dir = makeTempSettingsDir(L"future");
    const std::string original =
        "{\"schema_version\":99,\"theme\":\"light\",\"future_only\":\"data\"}";
    writeTextFile(dir + L"\\settings.json", original);
    ConfigManager config;
    CHECK(config.initializeAt(dir));
    CHECK(config.loadedSchemaVersion() == 99);
    CHECK(!config.lastMigrationNote().empty());
    CHECK(config.getSetting(L"theme", L"") == L"light");

    // The original file is preserved as a versioned backup, byte for byte.
    CHECK(std::filesystem::exists(std::filesystem::path(dir + L"\\settings.json.v99.backup")));
    CHECK(readTextFile(dir + L"\\settings.json.v99.backup") == original);

    // A later save keeps the newer version number and the unknown data.
    config.setSetting(L"window_width", L"1500");
    const nlohmann::json json = nlohmann::json::parse(readTextFile(dir + L"\\settings.json"));
    CHECK(json["schema_version"] == 99);
    CHECK(json["future_only"] == "data");
    CHECK(json["window_width"] == 1500);
    std::filesystem::remove_all(dir);
}

void testConfigManagerBackupRecovery() {
    section("phase9fb: atomic save and backup recovery");
    const std::wstring dir = makeTempSettingsDir(L"backup");
    {
        ConfigManager config;
        CHECK(config.initializeAt(dir));         // creates the primary
        config.setSetting(L"theme", L"light");    // backup <- defaults (dark)
        config.setSetting(L"ui_scale", L"1.5");   // backup <- theme light
    }
    CHECK(std::filesystem::exists(std::filesystem::path(dir + L"\\settings.json.bak")));

    // Corrupt the primary: recovery must use the last-good backup and must
    // never replace that backup with the corrupt data.
    writeTextFile(dir + L"\\settings.json", "{ this is not json ");
    ConfigManager recovered;
    CHECK(recovered.initializeAt(dir));
    CHECK(recovered.getSetting(L"theme", L"") == L"light");
    CHECK(recovered.lastMigrationNote().find("backup") != std::string::npos);
    const nlohmann::json primary =
        nlohmann::json::parse(readTextFile(dir + L"\\settings.json"));
    CHECK(primary["theme"] == "light");
    const nlohmann::json backup =
        nlohmann::json::parse(readTextFile(dir + L"\\settings.json.bak"));
    CHECK(backup["theme"] == "light");
    std::filesystem::remove_all(dir);
}

void testAiProfileManager() {
    section("phase9fb: ai profile manager");
    AiProfileManager mgr;
    int persistCalls = 0;
    mgr.initialize(nlohmann::json(), "",
        [&persistCalls](const nlohmann::json&, const std::string&) {
            ++persistCalls;
            return true;
        });
    CHECK(mgr.isInitialized());
    CHECK(mgr.profiles().size() >= 3);            // built-ins restored
    CHECK(mgr.activeProfileId() == "builtin-general");

    // Built-in protection.
    std::string err;
    CHECK(!mgr.deleteProfile("builtin-general", &err));
    CHECK(!err.empty());

    // Create.
    AiProfile draft;
    draft.name = "Test Profile";
    draft.systemInstructions = "Be terse.";
    std::string newId;
    CHECK(mgr.createProfile(draft, &newId, &err));
    CHECK(!newId.empty());
    auto created = mgr.find(newId);
    CHECK(created.has_value());
    CHECK(created && created->name == "Test Profile");

    // Edit.
    AiProfile edit = created.value_or(AiProfile{});
    edit.name = "Renamed";
    CHECK(mgr.updateProfile(newId, edit, &err));
    auto renamed = mgr.find(newId);
    CHECK(renamed && renamed->name == "Renamed");

    // Validation rejects oversize names.
    AiProfile invalid;
    invalid.name = std::string(kAiProfileNameLimit + 10, 'x');
    CHECK(!mgr.createProfile(invalid, nullptr, &err));
    CHECK(!err.empty());

    // Active selection, then deletion falls back to the general profile.
    CHECK(mgr.setActiveProfile(newId, &err));
    CHECK(mgr.activeProfileId() == newId);
    CHECK(mgr.deleteProfile(newId, &err));
    CHECK(mgr.activeProfileId() == "builtin-general");

    // Reset only applies to built-ins.
    CHECK(mgr.resetBuiltInProfile("builtin-general", &err));
    CHECK(!mgr.resetBuiltInProfile("does-not-exist", &err));

    // Persistence + reload through the JSON snapshot.
    AiProfileManager reloaded;
    reloaded.initialize(mgr.profilesJson(), mgr.activeProfileId(), nullptr);
    CHECK(reloaded.profiles().size() == mgr.profiles().size());
    CHECK(reloaded.activeProfileId() == mgr.activeProfileId());

    // Invalid stored data is skipped and built-ins are restored.
    AiProfileManager bad;
    nlohmann::json storedBad = nlohmann::json::array();
    storedBad.push_back(nlohmann::json{{"bogus", true}});
    bad.initialize(storedBad, "missing-profile", nullptr);
    CHECK(bad.profiles().size() >= 3);
    CHECK(!bad.lastWarning().empty());
    CHECK(bad.activeProfileId() == "builtin-general");

    // A failing persist callback rolls the create back.
    AiProfileManager failing;
    failing.initialize(nlohmann::json(), "",
        [](const nlohmann::json&, const std::string&) { return false; });
    const size_t before = failing.profiles().size();
    AiProfile draft2;
    draft2.name = "Wont Persist";
    CHECK(!failing.createProfile(draft2, nullptr, &err));
    CHECK(failing.profiles().size() == before);

    // Concurrency smoke test: concurrent readers complete without deadlock.
    std::vector<std::thread> readers;
    for (int i = 0; i < 4; ++i) {
        readers.emplace_back([&mgr]() {
            for (int n = 0; n < 50; ++n) {
                (void)mgr.profiles();
                (void)mgr.activeProfileId();
            }
        });
    }
    for (std::thread& reader : readers) {
        reader.join();
    }
    CHECK(mgr.profiles().size() >= 3);
}

void testPersonalizationContext() {
    section("phase9fd: personalization context and storage");
    const std::wstring dir = makeTempSettingsDir(L"personalization");
    writeTextFile(dir + L"\\settings.json",
        "{\"schema_version\":2,\"personalization_enabled\":true,"
        "\"personalization_resume\":\"RESUME_MARKER\","
        "\"personalization_skills\":\"SKILLS_MARKER\","
        "\"personalization_project_background\":\"PROJECT_MARKER\","
        "\"personalization_custom_instructions\":\"CUSTOM_MARKER\","
        "\"personalization_max_chars\":8000}");
    ConfigManager config;
    CHECK(config.initializeAt(dir));
    CHECK(config.getPersonalizationEnabled());

    // All four content fields are part of the combined context text.
    const std::string combined = answered::to_utf8(config.personalizationContextText());
    CHECK(combined.find("RESUME_MARKER") != std::string::npos);
    CHECK(combined.find("SKILLS_MARKER") != std::string::npos);
    CHECK(combined.find("PROJECT_MARKER") != std::string::npos);
    CHECK(combined.find("CUSTOM_MARKER") != std::string::npos);

    // Disabled: excluded from context but never deleted from storage.
    config.setPersonalizationEnabled(false);
    CHECK(config.personalizationContextText().empty());
    CHECK(config.getPersonalizationResume() == L"RESUME_MARKER");
    CHECK(config.getPersonalizationSkills() == L"SKILLS_MARKER");
    CHECK(config.getPersonalizationProjectBackground() == L"PROJECT_MARKER");
    CHECK(config.getPersonalizationCustomInstructions() == L"CUSTOM_MARKER");

    // Re-enabled: the saved values are restored into the context.
    config.setPersonalizationEnabled(true);
    CHECK(answered::to_utf8(config.personalizationContextText()).find(
        "RESUME_MARKER") != std::string::npos);

    // Clear: only the content is removed; enabled state and limit are kept.
    SettingsData cleared = config.getSettings();
    cleared.m_personalizationResume.clear();
    cleared.m_personalizationSkills.clear();
    cleared.m_personalizationProjectBackground.clear();
    cleared.m_personalizationCustomInstructions.clear();
    CHECK(config.trySetSettings(cleared));
    CHECK(config.personalizationContextText().empty());
    CHECK(config.getPersonalizationEnabled());
    CHECK(config.getPersonalizationMaxChars() == 8000);

    // Reset: documented defaults.
    config.setPersonalizationCustomInstructions(L"TO_BE_RESET");
    config.setPersonalizationEnabled(false);
    config.setPersonalizationMaxChars(1234);
    CHECK(config.trySetSettings(config.createDefaultSettings()));
    CHECK(config.getPersonalizationEnabled());
    CHECK(config.getPersonalizationCustomInstructions().empty());
    CHECK(config.getPersonalizationMaxChars() == 8000);

    // Persistence across reload.
    config.setPersonalizationCustomInstructions(L"PERSISTED_MARKER");
    ConfigManager reloaded;
    CHECK(reloaded.initializeAt(dir));
    CHECK(reloaded.getPersonalizationCustomInstructions() == L"PERSISTED_MARKER");
    CHECK(reloaded.getPersonalizationEnabled());

    // Oversized/invalid values are handled safely: the limit is clamped and
    // the setter truncates to the effective limit (the UI validates before
    // saving so users are never silently truncated).
    config.setPersonalizationMaxChars(1);
    CHECK(config.getPersonalizationMaxChars() == 8000);
    config.setPersonalizationMaxChars(100);
    config.setPersonalizationCustomInstructions(std::wstring(500, L'x'));
    CHECK(config.getPersonalizationCustomInstructions().size() == 100);

    // Budget integration: personalization stays a budgeted layer with the
    // Phase 9E-Fix priority rules.
    ContextBudget budget;
    budget.setMaxInput(400);
    budget.setMaxOutput(100);
    budget.setReserve(true, 0);
    const std::string bigPersonalization(300, 'p');
    auto plan = ContextBuilder::plan("SYS", "PROMPT", "", bigPersonalization,
                                     10, "SUMM", budget);
    CHECK(plan.personalizationIncluded);
    CHECK(!plan.attachmentsIncluded);
    CHECK(plan.usedChars <= 400);

    std::filesystem::remove_all(dir);
}

// ---------------------------------------------------------------------------
// Phase 9F-C: global AI defaults, provider/model validation and
// global-vs-conversation effective settings resolution.
// ---------------------------------------------------------------------------

// A provider with a known model list and explicit capabilities.
class ModelListProvider : public MockProvider {
public:
    ModelListProvider(std::vector<std::string> models,
                      ai::ProviderCapabilities capabilities,
                      std::string providerId)
        : MockProvider(MockProvider::Options{}, std::move(providerId)),
          m_models(std::move(models)), m_capabilities(capabilities) {}
    std::vector<std::string> knownModels() const override { return m_models; }
    ai::ProviderCapabilities capabilities() const override { return m_capabilities; }
private:
    std::vector<std::string> m_models;
    ai::ProviderCapabilities m_capabilities;
};

void testAiSettingsResolution() {
    section("phase9fc: effective AI settings resolution");

    ai::ProviderRegistry registry;
    ai::ProviderCapabilities caps;
    caps.streaming = true;
    caps.supportsTemperature = true;
    caps.supportsMaxTokens = true;
    registry.registerProvider(std::make_unique<ModelListProvider>(
        std::vector<std::string>{"model-a", "model-b"}, caps, "provider-a"));
    ai::ProviderCapabilities noTemp = caps;
    noTemp.supportsTemperature = false;
    registry.registerProvider(std::make_unique<ModelListProvider>(
        std::vector<std::string>{"claude-x"}, noTemp, "provider-notemp"));

    SettingsData global;
    global.m_aiProvider = L"provider-a";
    global.m_aiModel = L"model-a";
    global.m_aiTemperature = 0.3;
    global.m_aiTemperatureEnabled = true;
    global.m_aiMaxTokens = 256;

    // Global defaults resolve as configured.
    {
        const EffectiveAiSettings eff =
            resolveEffectiveAiSettings(global, nullptr, registry);
        CHECK(eff.providerId == "provider-a");
        CHECK(eff.modelId == "model-a");
        CHECK(!eff.providerFallback);
        CHECK(!eff.modelFallback);
        CHECK(eff.temperature.has_value());
        if (eff.temperature) CHECK(*eff.temperature == 0.3);
        CHECK(eff.maxTokens.has_value());
        if (eff.maxTokens) CHECK(*eff.maxTokens == 256);
    }

    // Invalid saved provider: visible fallback to the first registered.
    {
        SettingsData bad = global;
        bad.m_aiProvider = L"ghost-provider";
        const EffectiveAiSettings eff =
            resolveEffectiveAiSettings(bad, nullptr, registry);
        CHECK(eff.providerId == "provider-a");
        CHECK(eff.providerFallback);
        CHECK(!eff.providerNote.empty());
    }

    // Invalid saved model: visible fallback to the provider's first model.
    {
        SettingsData bad = global;
        bad.m_aiModel = L"not-a-real-model";
        const EffectiveAiSettings eff =
            resolveEffectiveAiSettings(bad, nullptr, registry);
        CHECK(eff.modelId == "model-a");
        CHECK(eff.modelFallback);
        CHECK(!eff.modelNote.empty());
    }

    // Conversation overrides win over global defaults, and a global change
    // does not overwrite them.
    {
        ai::Conversation conv("c1", "t", "p", "provider-a", "model-b");
        conv.temperature = 1.2;
        conv.maxTokens = 512;
        const EffectiveAiSettings eff =
            resolveEffectiveAiSettings(global, &conv, registry);
        CHECK(eff.providerId == "provider-a");
        CHECK(eff.modelId == "model-b");
        if (eff.temperature) CHECK(*eff.temperature == 1.2);
        if (eff.maxTokens) CHECK(*eff.maxTokens == 512);

        SettingsData changed = global;
        changed.m_aiProvider = L"provider-notemp";
        changed.m_aiModel = L"claude-x";
        changed.m_aiTemperature = 0.9;
        changed.m_aiMaxTokens = 1024;
        const EffectiveAiSettings eff2 =
            resolveEffectiveAiSettings(changed, &conv, registry);
        CHECK(eff2.providerId == "provider-a");
        CHECK(eff2.modelId == "model-b");
        if (eff2.temperature) CHECK(*eff2.temperature == 1.2);
        if (eff2.maxTokens) CHECK(*eff2.maxTokens == 512);
    }

    // Conversations without overrides use the CURRENT global defaults.
    {
        ai::Conversation conv("c2", "t", "p", "", "");
        const EffectiveAiSettings eff =
            resolveEffectiveAiSettings(global, &conv, registry);
        CHECK(eff.providerId == "provider-a");
        CHECK(eff.modelId == "model-a");
        if (eff.temperature) CHECK(*eff.temperature == 0.3);
        if (eff.maxTokens) CHECK(*eff.maxTokens == 256);
    }

    // Explicit request overrides win over conversation overrides.
    {
        ai::Conversation conv("c3", "t", "p", "", "");
        conv.temperature = 1.2;
        conv.maxTokens = 512;
        const EffectiveAiSettings eff =
            resolveEffectiveAiSettings(global, &conv, registry, 0.8, 128);
        if (eff.temperature) CHECK(*eff.temperature == 0.8);
        if (eff.maxTokens) CHECK(*eff.maxTokens == 128);
    }

    // Temperature validation.
    {
        std::string error;
        CHECK(validateTemperature(0.0, &error).has_value());
        CHECK(validateTemperature(2.0, &error).has_value());
        CHECK(!validateTemperature(-0.1, &error).has_value());
        CHECK(!error.empty());
        CHECK(!validateTemperature(2.1, &error).has_value());
        CHECK(!validateTemperature(std::numeric_limits<double>::quiet_NaN(), &error).has_value());
        CHECK(!validateTemperature(std::numeric_limits<double>::infinity(), &error).has_value());
    }

    // Maximum output token validation.
    {
        std::string error;
        CHECK(!validateMaxOutputTokens(0, &error).has_value()); // provider default
        CHECK(validateMaxOutputTokens(1, &error).has_value());
        CHECK(validateMaxOutputTokens(1000000, &error).has_value());
        CHECK(!validateMaxOutputTokens(-1, &error).has_value());
        CHECK(!validateMaxOutputTokens(1000001, &error).has_value());
    }

    // Invalid stored overrides are dropped with warnings, never sent.
    {
        ai::Conversation conv("c4", "t", "p", "", "");
        conv.temperature = 9.0;
        conv.maxTokens = -5;
        const EffectiveAiSettings eff =
            resolveEffectiveAiSettings(global, &conv, registry);
        CHECK(!eff.temperature.has_value());
        CHECK(!eff.maxTokens.has_value());
        CHECK(eff.warnings.size() >= 2);
    }

    // Provider capability rule: temperature dropped where unsupported.
    {
        SettingsData noTempGlobal = global;
        noTempGlobal.m_aiProvider = L"provider-notemp";
        noTempGlobal.m_aiModel = L"claude-x";
        const EffectiveAiSettings eff =
            resolveEffectiveAiSettings(noTempGlobal, nullptr, registry);
        CHECK(!eff.temperature.has_value());
        CHECK(!eff.warnings.empty());
        CHECK(eff.maxTokens.has_value());
    }

    // Globally disabled temperature is not applied.
    {
        SettingsData off = global;
        off.m_aiTemperatureEnabled = false;
        const EffectiveAiSettings eff =
            resolveEffectiveAiSettings(off, nullptr, registry);
        CHECK(!eff.temperature.has_value());
    }
}

void testAiDefaultsPersistence() {
    section("phase9fc: AI defaults persistence and migration");
    const std::wstring dir = makeTempSettingsDir(L"aidefaults");

    // A version-2 file without the new keys migrates with safe defaults.
    writeTextFile(dir + L"\\settings.json",
        "{\"schema_version\":2,\"theme\":\"dark\",\"ai_provider\":\"openai\","
        "\"ai_model\":\"gpt-4o-mini\"}");
    ConfigManager config;
    CHECK(config.initializeAt(dir));
    CHECK(config.loadedSchemaVersion() == 2);
    const SettingsData migrated = config.getSettings();
    CHECK(migrated.m_aiTemperature == 0.5);
    CHECK(!migrated.m_aiTemperatureEnabled);
    CHECK(migrated.m_aiMaxTokens == 0);
    CHECK(migrated.m_aiProvider == L"openai");

    // Save new defaults and reload them.
    SettingsData updated = config.getSettings();
    updated.m_aiProvider = L"groq";
    updated.m_aiModel = L"llama-3.1-70b";
    updated.m_aiTemperature = 1.1;
    updated.m_aiTemperatureEnabled = true;
    updated.m_aiMaxTokens = 512;
    CHECK(config.trySetSettings(updated));

    ConfigManager reloaded;
    CHECK(reloaded.initializeAt(dir));
    const SettingsData restored = reloaded.getSettings();
    CHECK(restored.m_aiProvider == L"groq");
    CHECK(restored.m_aiModel == L"llama-3.1-70b");
    CHECK(restored.m_aiTemperature == 1.1);
    CHECK(restored.m_aiTemperatureEnabled);
    CHECK(restored.m_aiMaxTokens == 512);
    const nlohmann::json json =
        nlohmann::json::parse(readTextFile(dir + L"\\settings.json"));
    CHECK(json["schema_version"] == ConfigManager::kCurrentSchemaVersion);

    // Out-of-range stored AI defaults are repaired on load.
    writeTextFile(dir + L"\\settings.json",
        "{\"schema_version\":3,\"ai_temperature\":99.0,\"ai_max_tokens\":-7}");
    ConfigManager repaired;
    CHECK(repaired.initializeAt(dir));
    CHECK(repaired.getSettings().m_aiTemperature == 0.5);
    CHECK(repaired.getSettings().m_aiMaxTokens == 0);

    std::filesystem::remove_all(dir);
}

void testConversationGenerationOverrides() {
    section("phase9fc: conversation generation overrides persist");
    ConversationManager mgr;
    mgr.initialize(nlohmann::json(), "", nullptr);
    const std::string id = mgr.activeConversationId();
    std::string err;
    CHECK(mgr.setConversationGeneration(id, 1.25, 300, &err));
    auto conv = mgr.find(id);
    CHECK(conv.has_value());
    if (conv) {
        CHECK(conv->temperature.has_value());
        if (conv->temperature) CHECK(*conv->temperature == 1.25);
        if (conv->maxTokens) CHECK(*conv->maxTokens == 300);
    }

    // JSON round trip.
    ConversationManager reloaded;
    reloaded.initialize(mgr.conversationsJson(), id, nullptr);
    auto conv2 = reloaded.find(id);
    CHECK(conv2.has_value());
    if (conv2) {
        CHECK(conv2->temperature.has_value());
        if (conv2->temperature) CHECK(*conv2->temperature == 1.25);
    }

    // Clearing removes the override.
    CHECK(reloaded.setConversationGeneration(id, std::nullopt, std::nullopt, &err));
    auto conv3 = reloaded.find(id);
    if (conv3) {
        CHECK(!conv3->temperature.has_value());
        CHECK(!conv3->maxTokens.has_value());
    }
    CHECK(!mgr.setConversationGeneration("missing", 0.5, 100, &err));
}

// ---------------------------------------------------------------------------
// Phase 9F-E: appearance settings persistence and shared, non-compounding
// ImGui style scaling.
// ---------------------------------------------------------------------------

void testAppearanceSettingsPersistence() {
    section("phase9fe: appearance settings persistence");
    const std::wstring dir = makeTempSettingsDir(L"appearance");
    ConfigManager config;
    CHECK(config.initializeAt(dir));

    SettingsData updated = config.getSettings();
    updated.m_uiScale = 1.5f;
    updated.m_theme = L"light";
    updated.m_assistantOpacity = 0.75f;
    updated.m_assistantAlwaysOnTop = true;
    CHECK(config.trySetSettings(updated));

    ConfigManager reloaded;
    CHECK(reloaded.initializeAt(dir));
    const SettingsData restored = reloaded.getSettings();
    CHECK(restored.m_uiScale == 1.5f);
    CHECK(restored.m_theme == L"light");
    CHECK(restored.m_assistantOpacity == 0.75f);
    CHECK(restored.m_assistantAlwaysOnTop);

    // Out-of-range stored values are clamped on load; one bad field must not
    // reset the others.
    writeTextFile(dir + L"\\settings.json",
        "{\"schema_version\":3,\"ui_scale\":99.0,\"assistant_opacity\":-5.0,"
        "\"theme\":\"light\"}");
    ConfigManager clamped;
    CHECK(clamped.initializeAt(dir));
    CHECK(clamped.getSettings().m_uiScale == 2.0f);
    CHECK(clamped.getSettings().m_assistantOpacity == 0.3f);
    CHECK(clamped.getSettings().m_theme == L"light");

    // Assistant geometry persistence remains intact.
    config.setAssistantGeometry(120, 80, 640, 480);
    ConfigManager geometry;
    CHECK(geometry.initializeAt(dir));
    const SettingsData geo = geometry.getSettings();
    CHECK(geo.m_assistantX == 120);
    CHECK(geo.m_assistantY == 80);
    CHECK(geo.m_assistantWidth == 640);
    CHECK(geo.m_assistantHeight == 480);

    std::filesystem::remove_all(dir);
}

void testStyleScaling() {
    section("phase9fe: non-compounding shared style scaling");
    ImGuiContext* contextA = ImGui::CreateContext();
    CHECK(contextA != nullptr);
    if (contextA == nullptr) {
        return;
    }
    ImGui::SetCurrentContext(contextA);

    ui::applyAnsweredStyle(false, 1.0f);
    const float basePadding = ImGui::GetStyle().WindowPadding.x;
    const float baseSpacing = ImGui::GetStyle().ItemSpacing.x;
    CHECK(ImGui::GetIO().FontGlobalScale == 1.0f);
    CHECK(basePadding > 0.0f);

    ui::applyAnsweredStyle(false, 2.0f);
    const float scaledPadding = ImGui::GetStyle().WindowPadding.x;
    CHECK(scaledPadding > basePadding);
    CHECK(ImGui::GetIO().FontGlobalScale == 2.0f);

    // Re-applying the same scale must not compound.
    ui::applyAnsweredStyle(false, 2.0f);
    CHECK(ImGui::GetStyle().WindowPadding.x == scaledPadding);

    // Switching back restores the base metrics exactly.
    ui::applyAnsweredStyle(false, 1.0f);
    CHECK(ImGui::GetStyle().WindowPadding.x == basePadding);
    CHECK(ImGui::GetStyle().ItemSpacing.x == baseSpacing);
    CHECK(ImGui::GetIO().FontGlobalScale == 1.0f);

    // The supported range is enforced.
    ui::applyAnsweredStyle(false, 10.0f);
    CHECK(ImGui::GetIO().FontGlobalScale == 2.0f);
    ui::applyAnsweredStyle(false, 0.1f);
    CHECK(ImGui::GetIO().FontGlobalScale == 0.5f);

    // A second context gets its own style; changing one never leaks into the
    // other.
    ImGuiContext* contextB = ImGui::CreateContext();
    CHECK(contextB != nullptr);
    if (contextB != nullptr) {
        ImGui::SetCurrentContext(contextB);
        ui::applyAnsweredStyle(false, 1.5f);
        const float sharedPadding = ImGui::GetStyle().WindowPadding.x;
        ImGui::SetCurrentContext(contextA);
        ui::applyAnsweredStyle(false, 1.5f);
        CHECK(ImGui::GetStyle().WindowPadding.x == sharedPadding);
        ImGui::SetCurrentContext(contextB);
        ui::applyAnsweredStyle(true, 1.5f); // light theme in B only
        ImGui::SetCurrentContext(contextA);
        CHECK(ImGui::GetStyle().WindowPadding.x == sharedPadding); // A unchanged
        ImGui::DestroyContext(contextB);
    }
    ImGui::DestroyContext(contextA);
}

// ---------------------------------------------------------------------------
// Phase 9F-F: configuration integrity, single serializer and provider
// registry extensibility.
// ---------------------------------------------------------------------------

void testUnknownKeyIntegrity() {
    section("phase9ff: unknown configuration key integrity");
    const std::wstring dir = makeTempSettingsDir(L"unknownkeys");
    writeTextFile(dir + L"\\settings.json",
        "{\"schema_version\":3,\"theme\":\"dark\","
        "\"unknown_string\":\"kept\","
        "\"unknown_number\":42.5,"
        "\"unknown_bool\":true,"
        "\"unknown_array\":[1,\"two\",false],"
        "\"unknown_nested\":{\"level1\":{\"level2\":[null,\"x\"]}},"
        "\"unknown_null\":null}");
    ConfigManager config;
    CHECK(config.initializeAt(dir));

    // A known setting update keeps every unknown key and its exact type.
    config.setSetting(L"theme", L"light");
    nlohmann::json json =
        nlohmann::json::parse(readTextFile(dir + L"\\settings.json"));
    CHECK(json["theme"] == "light");
    CHECK(json["unknown_string"] == "kept");
    CHECK(json["unknown_number"] == 42.5);
    CHECK(json["unknown_bool"] == true);
    CHECK(json["unknown_array"].size() == 3);
    CHECK(json["unknown_array"][1] == "two");
    CHECK(json["unknown_nested"]["level1"]["level2"][0].is_null());
    CHECK(json["unknown_nested"]["level1"]["level2"][1] == "x");
    CHECK(json["unknown_null"].is_null());

    // Repeated save/load round trips keep the unknown data stable.
    for (int i = 0; i < 3; ++i) {
        ConfigManager again;
        CHECK(again.initializeAt(dir));
        again.setSetting(L"ui_scale", L"1.25");
    }
    json = nlohmann::json::parse(readTextFile(dir + L"\\settings.json"));
    CHECK(json["unknown_string"] == "kept");
    CHECK(json["unknown_nested"]["level1"]["level2"][1] == "x");
    CHECK(json["unknown_null"].is_null());

    // Profile updates do not discard unrelated configuration.
    config.setAiProfileData(nlohmann::json::array(), L"builtin-general");
    json = nlohmann::json::parse(readTextFile(dir + L"\\settings.json"));
    CHECK(json["unknown_string"] == "kept");
    CHECK(json["ai_active_profile"] == "builtin-general");

    // Conversation data updates do not discard unknown keys either.
    config.setConversationData(nlohmann::json::array(), L"conv-1");
    json = nlohmann::json::parse(readTextFile(dir + L"\\settings.json"));
    CHECK(json["unknown_array"].size() == 3);
    CHECK(json["active_conversation_id"] == "conv-1");

    // Unknown keys nested inside retained objects (profile entries) survive.
    writeTextFile(dir + L"\\settings.json",
        "{\"schema_version\":3,\"ai_profiles\":[{\"id\":\"p1\",\"name\":\"P\","
        "\"future\":{\"x\":1}}],\"ai_active_profile\":\"p1\"}");
    ConfigManager nested;
    CHECK(nested.initializeAt(dir));
    nested.setSetting(L"theme", L"light");
    json = nlohmann::json::parse(readTextFile(dir + L"\\settings.json"));
    CHECK(json["ai_profiles"][0]["future"]["x"] == 1);

    std::filesystem::remove_all(dir);
}

void testAtomicSaveFailure() {
    section("phase9ff: atomic save failure keeps the last good file");
    const std::wstring dir = makeTempSettingsDir(L"savefail");
    ConfigManager config;
    CHECK(config.initializeAt(dir));
    config.setSetting(L"theme", L"light");
    const std::string before = readTextFile(dir + L"\\settings.json");

    // Block the temp file path with a directory so the write must fail.
    const std::wstring tempPath = dir + L"\\settings.json.tmp";
    CHECK(CreateDirectoryW(tempPath.c_str(), nullptr) != 0);

    SettingsData changed = config.getSettings();
    changed.m_theme = L"dark";
    CHECK(!config.trySetSettings(changed)); // failure reported honestly

    // The primary file is untouched and still valid.
    CHECK(readTextFile(dir + L"\\settings.json") == before);
    const nlohmann::json json = nlohmann::json::parse(before);
    CHECK(json["theme"] == "light");

    // Removing the blocker lets the next save succeed.
    CHECK(RemoveDirectoryW(tempPath.c_str()) != 0);
    CHECK(config.trySetSettings(changed));
    const nlohmann::json after =
        nlohmann::json::parse(readTextFile(dir + L"\\settings.json"));
    CHECK(after["theme"] == "dark");

    std::filesystem::remove_all(dir);
}

void testProviderRegistryIntegrity() {
    section("phase9ff: provider registry integrity");
    ProviderRegistry registry;

    // All seven production providers register successfully.
    CHECK(registry.registerProvider(std::make_unique<OpenAiProvider>()));
    CHECK(registry.registerProvider(std::make_unique<GroqProvider>()));
    CHECK(registry.registerProvider(std::make_unique<DeepSeekProvider>()));
    CHECK(registry.registerProvider(std::make_unique<ZaiProvider>()));
    CHECK(registry.registerProvider(std::make_unique<AnthropicProvider>()));
    CHECK(registry.registerProvider(std::make_unique<GeminiProvider>()));
    CHECK(registry.registerProvider(std::make_unique<OllamaProvider>()));
    CHECK(registry.size() == 7);
    CHECK(registry.find("openai") != nullptr);
    CHECK(registry.find("groq") != nullptr);
    CHECK(registry.find("deepseek") != nullptr);
    CHECK(registry.find("zai") != nullptr);
    CHECK(registry.find("anthropic") != nullptr);
    CHECK(registry.find("gemini") != nullptr);
    CHECK(registry.find("ollama") != nullptr);
    CHECK(registry.defaultProvider() != nullptr);

    // Duplicate ids are rejected deterministically; the registry is stable.
    ai::ProviderCapabilities caps;
    caps.streaming = true;
    Provider* original = registry.find("openai");
    CHECK(!registry.registerProvider(std::make_unique<ModelListProvider>(
        std::vector<std::string>{"x"}, caps, "openai")));
    CHECK(registry.size() == 7);
    CHECK(registry.find("openai") == original); // never replaced
    CHECK(!registry.lastRegistrationError().empty());

    // Empty and malformed ids are rejected.
    CHECK(!registry.registerProvider(std::make_unique<ModelListProvider>(
        std::vector<std::string>{"x"}, caps, "")));
    CHECK(!registry.registerProvider(std::make_unique<ModelListProvider>(
        std::vector<std::string>{"x"}, caps, "bad id!")));
    CHECK(!registry.registerProvider(std::unique_ptr<ai::Provider>{}));
    CHECK(registry.size() == 7);

    // Lookup of an unknown id is null.
    CHECK(registry.find("does-not-exist") == nullptr);
}

// ============================================================================
// Phase 9E targeted tests: capture geometry/flow, image pipeline, providers
// ============================================================================

std::vector<unsigned char> makeTestPng(int width, int height)
{
    std::vector<unsigned char> bgra(static_cast<size_t>(width) *
                                   static_cast<size_t>(height) * 4u, 0);
    for (size_t i = 0; i < bgra.size(); i += 4) {
        bgra[i + 0] = 10;
        bgra[i + 1] = 20;
        bgra[i + 2] = 30;
        bgra[i + 3] = 255;
    }
    return encodePngFromBgra(width, height, bgra.data());
}

std::vector<unsigned char> makeTestJpeg(int width, int height)
{
    std::vector<unsigned char> bytes = { 0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10 };
    bytes.insert(bytes.end(), 14, 'J'); // APP0 payload (length 16 - 2)
    bytes.push_back(0xFF);
    bytes.push_back(0xC0); // SOF0
    bytes.push_back(0x00);
    bytes.push_back(0x11); // segment length 17
    bytes.push_back(0x08); // precision
    bytes.push_back(static_cast<unsigned char>((height >> 8) & 0xFF));
    bytes.push_back(static_cast<unsigned char>(height & 0xFF));
    bytes.push_back(static_cast<unsigned char>((width >> 8) & 0xFF));
    bytes.push_back(static_cast<unsigned char>(width & 0xFF));
    bytes.insert(bytes.end(), 10, 0);
    return bytes;
}

std::vector<unsigned char> makeTestBmp(int width, int height)
{
    std::vector<unsigned char> bytes(54, 0);
    bytes[0] = 'B';
    bytes[1] = 'M';
    bytes[14] = 40; // BITMAPINFOHEADER
    bytes[18] = static_cast<unsigned char>(width & 0xFF);
    bytes[19] = static_cast<unsigned char>((width >> 8) & 0xFF);
    bytes[22] = static_cast<unsigned char>(height & 0xFF);
    bytes[23] = static_cast<unsigned char>((height >> 8) & 0xFF);
    return bytes;
}

std::vector<unsigned char> makeTestWebpVp8x(int width, int height)
{
    std::vector<unsigned char> bytes(30, 0);
    bytes[0] = 'R'; bytes[1] = 'I'; bytes[2] = 'F'; bytes[3] = 'F';
    bytes[8] = 'W'; bytes[9] = 'E'; bytes[10] = 'B'; bytes[11] = 'P';
    bytes[12] = 'V'; bytes[13] = 'P'; bytes[14] = '8'; bytes[15] = 'X';
    bytes[16] = 10; // chunk size
    const int w = width - 1;
    const int h = height - 1;
    bytes[24] = static_cast<unsigned char>(w & 0xFF);
    bytes[25] = static_cast<unsigned char>((w >> 8) & 0xFF);
    bytes[26] = static_cast<unsigned char>((w >> 16) & 0xFF);
    bytes[27] = static_cast<unsigned char>(h & 0xFF);
    bytes[28] = static_cast<unsigned char>((h >> 8) & 0xFF);
    bytes[29] = static_cast<unsigned char>((h >> 16) & 0xFF);
    return bytes;
}

void testCaptureGeometry()
{
    section("phase9e: capture geometry and region validation");

    CaptureRect rect = normalizeCaptureSelection(10, 20, 40, 60);
    CHECK((rect == CaptureRect{ 10, 20, 30, 40 }));
    rect = normalizeCaptureSelection(40, 60, 10, 20);
    CHECK((rect == CaptureRect{ 10, 20, 30, 40 }));
    rect = normalizeCaptureSelection(40, 20, 10, 60);
    CHECK((rect == CaptureRect{ 10, 20, 30, 40 }));

    CHECK(!isValidCaptureRegion(CaptureRect{ 0, 0, 0, 10 }));
    CHECK(!isValidCaptureRegion(CaptureRect{ 0, 0, 10, 0 }));
    CHECK(!isValidCaptureRegion(CaptureRect{ 0, 0, -5, 5 }));
    CHECK(isValidCaptureRegion(CaptureRect{ 0, 0, 1, 1 }));

    CHECK((clampCaptureRect(CaptureRect{ -5, -5, 20, 20 }, 100, 100) ==
           CaptureRect{ 0, 0, 15, 15 }));
    CHECK((clampCaptureRect(CaptureRect{ 90, 90, 30, 30 }, 100, 100) ==
           CaptureRect{ 90, 90, 10, 10 }));
    CHECK((clampCaptureRect(CaptureRect{ 0, 0, 10, 10 }, 0, 100) == CaptureRect{}));

    CHECK((clientToScreenRect(CaptureRect{ 5, 5, 10, 10 }, -100, 30) ==
           CaptureRect{ -95, 35, 10, 10 }));

    float w = 0.0f;
    float h = 0.0f;
    fitImageSize(800, 600, 400, 400, &w, &h);
    CHECK(w == 400.0f && h == 300.0f);
    fitImageSize(100, 50, 400, 400, &w, &h);
    CHECK(w == 100.0f && h == 50.0f); // never upscales
    fitImageSize(0, 50, 400, 400, &w, &h);
    CHECK(w == 0.0f && h == 0.0f);
}

void testCaptureFlowState()
{
    section("phase9e: capture flow and explicit send rules");

    CaptureFlowState flow;
    CHECK(flow.flow() == CaptureFlow::Idle);
    CHECK(!flow.hasAttachment());
    CHECK(!flow.requestSend()); // nothing to send while idle

    flow.begin();
    CHECK(flow.flow() == CaptureFlow::Selecting);
    CHECK(!flow.selectRegion(0, 0)); // invalid regions never reach preview
    CHECK(!flow.selectRegion(0, 10));
    CHECK(flow.flow() == CaptureFlow::Selecting);
    CHECK(flow.selectRegion(10, 10));
    CHECK(flow.flow() == CaptureFlow::Preview);

    CHECK(!flow.hasAttachment());
    CHECK(!flow.sendRequested()); // preview never sends
    CHECK(flow.confirm());
    CHECK(flow.flow() == CaptureFlow::Attached);
    CHECK(flow.hasAttachment());
    CHECK(!flow.sendRequested()); // confirm alone never sends

    CHECK(!flow.confirm()); // no double confirm
    CHECK(flow.requestSend()); // explicit user send
    CHECK(flow.sendRequested());
    flow.consumeSend();
    CHECK(!flow.sendRequested());

    flow.retake();
    CHECK(flow.flow() == CaptureFlow::Selecting);
    CHECK(!flow.hasAttachment());
    CHECK(!flow.sendRequested());

    CHECK(flow.selectRegion(4, 4));
    flow.cancel();
    CHECK(flow.flow() == CaptureFlow::Cancelled);
    CHECK(!flow.hasAttachment());
    CHECK(!flow.requestSend());

    flow.begin();
    flow.selectRegion(2, 2);
    flow.confirm();
    flow.cancel(); // cancelling drops the attachment and any send
    CHECK(!flow.hasAttachment());
    CHECK(!flow.sendRequested());

    flow.reset();
    CHECK(flow.flow() == CaptureFlow::Idle);
}

void testImageDataParsing()
{
    section("phase9e: image format detection and dimensions");

    int w = 0;
    int h = 0;

    const std::vector<unsigned char> png = makeTestPng(100, 50);
    CHECK(detectImageFormat(png) == ImageFormat::Png);
    CHECK(readImageDimensions(ImageFormat::Png, png, &w, &h));
    CHECK(w == 100 && h == 50);

    const std::vector<unsigned char> jpeg = makeTestJpeg(64, 32);
    CHECK(detectImageFormat(jpeg) == ImageFormat::Jpeg);
    CHECK(readImageDimensions(ImageFormat::Jpeg, jpeg, &w, &h));
    CHECK(w == 64 && h == 32);

    const std::vector<unsigned char> bmp = makeTestBmp(7, 9);
    CHECK(detectImageFormat(bmp) == ImageFormat::Bmp);
    CHECK(readImageDimensions(ImageFormat::Bmp, bmp, &w, &h));
    CHECK(w == 7 && h == 9);

    const std::vector<unsigned char> webp = makeTestWebpVp8x(100, 50);
    CHECK(detectImageFormat(webp) == ImageFormat::Webp);
    CHECK(readImageDimensions(ImageFormat::Webp, webp, &w, &h));
    CHECK(w == 100 && h == 50);

    const std::vector<unsigned char> garbage = { 'h', 'e', 'l', 'l', 'o' };
    CHECK(detectImageFormat(garbage) == ImageFormat::Unknown);
    CHECK(!readImageDimensions(ImageFormat::Unknown, garbage, &w, &h));

    const std::vector<unsigned char> truncated = { 0x89, 'P', 'N', 'G',
                                                   0x0D, 0x0A, 0x1A, 0x0A };
    CHECK(detectImageFormat(truncated) == ImageFormat::Png);
    CHECK(!readImageDimensions(ImageFormat::Png, truncated, &w, &h));

    CHECK(std::string(imageMimeType(ImageFormat::Png)) == "image/png");
    CHECK(std::string(imageMimeType(ImageFormat::Jpeg)) == "image/jpeg");
    CHECK(isSupportedImageMime("image/jpeg"));
    CHECK(!isSupportedImageMime("image/gif"));
    CHECK(!isSupportedImageMime(""));
}

void testPngEncoder()
{
    section("phase9e: PNG encoding of captured pixels");

    std::vector<unsigned char> bgra(4 * 4, 0); // 2x2
    for (int i = 0; i < 4; ++i) {
        bgra[i * 4 + 0] = static_cast<unsigned char>(i + 1);
        bgra[i * 4 + 1] = static_cast<unsigned char>(i + 10);
        bgra[i * 4 + 2] = static_cast<unsigned char>(i + 20);
        bgra[i * 4 + 3] = 255;
    }

    const std::vector<unsigned char> png = encodePngFromBgra(2, 2, bgra.data());
    CHECK(!png.empty());
    CHECK(png.size() > 8 && png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G');

    int w = 0;
    int h = 0;
    CHECK(readImageDimensions(ImageFormat::Png, png, &w, &h));
    CHECK(w == 2 && h == 2);

    const std::string tail(png.end() - 8, png.end());
    CHECK(tail.find("IEND") != std::string::npos);

    CHECK(encodePngFromBgra(0, 2, bgra.data()).empty());
    CHECK(encodePngFromBgra(2, 0, bgra.data()).empty());
    CHECK(encodePngFromBgra(2, 2, nullptr).empty());
}

void testBase64Encoding()
{
    section("phase9e: base64 image payload encoding");

    auto encode = [](const std::string& text) {
        return base64Encode(reinterpret_cast<const unsigned char*>(text.data()),
                            text.size());
    };
    CHECK(encode("") == "");
    CHECK(encode("f") == "Zg==");
    CHECK(encode("fo") == "Zm8=");
    CHECK(encode("foo") == "Zm9v");
    CHECK(encode("foob") == "Zm9vYg==");
    CHECK(encode("fooba") == "Zm9vYmE=");
    CHECK(encode("foobar") == "Zm9vYmFy");

    const std::vector<unsigned char> binary = { 0x00, 0xFF, 0x10 };
    CHECK(base64Encode(binary) == "AP8Q");

    CHECK(imageDataUrl("image/png", std::vector<unsigned char>{ 'a' }) ==
          "data:image/png;base64,YQ==");

    std::string error;
    CHECK(validateImagePayload("image/png", 10, &error));
    CHECK(!validateImagePayload("", 10, &error));
    CHECK(!validateImagePayload("image/png", 0, &error));
    CHECK(!validateImagePayload("image/png", kMaxImageBytes + 1, &error));
    CHECK(!validateImagePayload("image/gif", 10, &error));
    CHECK(!error.empty());
}

void testImageAttachmentPipeline()
{
    section("phase9e: image attachments preserve binary data");

    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() /
        ("answered_img_" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);

    const fs::path pngPath = dir / "shot.png";
    {
        const std::vector<unsigned char> png = makeTestPng(3, 2);
        std::ofstream out(pngPath, std::ios::binary);
        out.write(reinterpret_cast<const char*>(png.data()),
                  static_cast<std::streamsize>(png.size()));
    }

    const Attachment png = DocumentExtractor::extract(pngPath.string());
    CHECK(png.ok());
    CHECK(png.isImage);
    CHECK(png.image.mimeType == "image/png");
    CHECK(png.image.width == 3 && png.image.height == 2);
    CHECK(!png.image.bytes.empty());
    CHECK(png.text.empty());

    // A renamed non-image is rejected by content sniffing, not by extension.
    const fs::path badPath = dir / "bad.png";
    {
        std::ofstream out(badPath, std::ios::binary);
        out << "not an image";
    }
    const Attachment bad = DocumentExtractor::extract(badPath.string());
    CHECK(!bad.ok());
    CHECK(!bad.image.valid());

    AttachmentSet set;
    std::string error;
    CHECK(set.add(pngPath.string(), &error));
    CHECK(set.size() == 1);
    CHECK(set.imageItems().size() == 1);
    CHECK(set.buildContext().find("DOC_START") == std::string::npos);
    CHECK(set.metadataSummary().find("shot.png") != std::string::npos);
    CHECK(!set.add(pngPath.string(), &error)); // duplicate prevention
    CHECK(set.remove(0));
    CHECK(set.empty());
    set.clear();

    // Count limit (including images) is enforced.
    const fs::path textA = dir / "a.txt";
    const fs::path textB = dir / "b.txt";
    const fs::path textC = dir / "c.txt";
    for (const fs::path& path : { textA, textB, textC }) {
        std::ofstream out(path, std::ios::binary);
        out << "hello";
    }
    ExtractionLimits limits;
    limits.maxAttachments = 2;
    AttachmentSet limited(limits);
    CHECK(limited.add(pngPath.string(), &error));
    CHECK(limited.add(textA.string(), &error));
    CHECK(!limited.add(textB.string(), &error));
    CHECK(limited.size() == 2);

    fs::remove_all(dir);
}

void testProviderImageCapabilities()
{
    section("phase9e: per-model image capabilities");

    OpenAiProvider openai;
    CHECK(openai.supportsImageForModel("gpt-4o-mini"));
    CHECK(openai.supportsImageForModel("gpt-4.1"));
    CHECK(!openai.supportsImageForModel("gpt-3.5-turbo"));
    CHECK(!openai.supportsImageForModel(""));

    GroqProvider groq;
    CHECK(!groq.supportsImageForModel("llama-3.3-70b-versatile"));
    CHECK(!groq.supportsImageForModel("gpt-4o"));
    CHECK(!groq.capabilities().supportsImage);

    DeepSeekProvider deepseek;
    CHECK(!deepseek.supportsImageForModel("deepseek-chat"));
    CHECK(!deepseek.supportsImageForModel("gpt-4o"));
    CHECK(!deepseek.capabilities().supportsImage);

    ZaiProvider zai;
    CHECK(zai.supportsImageForModel("glm-4v-plus"));
    CHECK(!zai.supportsImageForModel("glm-4-plus"));

    OllamaProvider ollama;
    CHECK(ollama.supportsImageForModel("llava:13b"));
    CHECK(ollama.supportsImageForModel("moondream"));
    CHECK(!ollama.supportsImageForModel("llama3:8b"));

    AnthropicProvider anthropic;
    CHECK(anthropic.supportsImageForModel("claude-sonnet-4-5"));
    CHECK(!anthropic.supportsImageForModel("claude-2.1"));

    GeminiProvider gemini;
    CHECK(gemini.supportsImageForModel("gemini-2.5-flash"));
    CHECK(!gemini.supportsImageForModel("text-embedding-004"));
}

Request makeImageRequest(const std::string& providerId, const std::string& model,
                         int imageCount = 1)
{
    Request request;
    request.providerId = providerId;
    request.model = model;
    request.messages.push_back(ChatMessage{ Role::User, "What is in this image?" });
    const std::vector<unsigned char> png = makeTestPng(4, 3);
    for (int i = 0; i < imageCount; ++i) {
        ImageAttachment image;
        image.mimeType = "image/png";
        image.width = 4;
        image.height = 3;
        image.bytes = png;
        request.images.push_back(std::move(image));
    }
    return request;
}

bool buildThrows(const Provider& provider, const Request& request)
{
    try {
        provider.buildRequest(request, "test-key-not-real");
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

void testProviderImageSerialization()
{
    section("phase9e: provider-specific image serialization");

    OpenAiProvider openai;
    const HttpRequest openaiHttp =
        openai.buildRequest(makeImageRequest("openai", "gpt-4o", 2), "test-key");
    const nlohmann::json openaiBody = nlohmann::json::parse(openaiHttp.body);
    CHECK(openaiBody["messages"].is_array());
    const nlohmann::json& openaiLast = openaiBody["messages"].back();
    CHECK(openaiLast["role"] == "user");
    CHECK(openaiLast["content"].is_array());
    size_t openaiImageParts = 0;
    size_t openaiTextParts = 0;
    for (const nlohmann::json& part : openaiLast["content"]) {
        if (part["type"] == "image_url") {
            ++openaiImageParts;
            CHECK(part["image_url"]["url"].get<std::string>().rfind(
                      "data:image/png;base64,", 0) == 0);
        } else if (part["type"] == "text") {
            ++openaiTextParts;
        }
    }
    CHECK(openaiImageParts == 2);
    CHECK(openaiTextParts == 1);
    CHECK(buildThrows(openai, makeImageRequest("openai", "gpt-3.5-turbo")));

    GroqProvider groq;
    CHECK(buildThrows(groq, makeImageRequest("groq", "gpt-4o")));

    DeepSeekProvider deepseek;
    CHECK(buildThrows(deepseek, makeImageRequest("deepseek", "gpt-4o")));

    ZaiProvider zai;
    const nlohmann::json zaiBody = nlohmann::json::parse(
        zai.buildRequest(makeImageRequest("z.ai", "glm-4v-plus"), "k").body);
    CHECK(zaiBody["messages"].back()["content"].is_array());
    CHECK(buildThrows(zai, makeImageRequest("z.ai", "glm-4-plus")));
    {
        Request bmpRequest = makeImageRequest("z.ai", "glm-4v-plus");
        bmpRequest.images[0].mimeType = "image/bmp";
        CHECK(buildThrows(zai, bmpRequest));
    }

    AnthropicProvider anthropic;
    const nlohmann::json anthropicBody = nlohmann::json::parse(
        anthropic.buildRequest(makeImageRequest("anthropic", "claude-sonnet-4-5"), "k").body);
    const nlohmann::json& anthropicContent = anthropicBody["messages"].back()["content"];
    CHECK(anthropicContent.is_array());
    bool sawAnthropicImage = false;
    for (const nlohmann::json& block : anthropicContent) {
        if (block["type"] == "image") {
            sawAnthropicImage = true;
            CHECK(block["source"]["type"] == "base64");
            CHECK(block["source"]["media_type"] == "image/png");
            CHECK(!block["source"]["data"].get<std::string>().empty());
        }
    }
    CHECK(sawAnthropicImage);
    CHECK(buildThrows(anthropic, makeImageRequest("anthropic", "claude-2.1")));
    {
        Request bmpRequest = makeImageRequest("anthropic", "claude-sonnet-4-5");
        bmpRequest.images[0].mimeType = "image/bmp";
        CHECK(buildThrows(anthropic, bmpRequest));
    }

    GeminiProvider gemini;
    const nlohmann::json geminiBody = nlohmann::json::parse(
        gemini.buildRequest(makeImageRequest("gemini", "gemini-2.5-flash"), "k").body);
    bool sawInlineData = false;
    for (const nlohmann::json& part : geminiBody["contents"].back()["parts"]) {
        if (part.contains("inline_data")) {
            sawInlineData = true;
            CHECK(part["inline_data"]["mime_type"] == "image/png");
            CHECK(!part["inline_data"]["data"].get<std::string>().empty());
        }
    }
    CHECK(sawInlineData);
    CHECK(buildThrows(gemini, makeImageRequest("gemini", "text-embedding-004")));

    OllamaProvider ollama;
    const nlohmann::json ollamaBody = nlohmann::json::parse(
        ollama.buildRequest(makeImageRequest("ollama", "llava:13b"), "").body);
    CHECK(ollamaBody["messages"].back()["images"].is_array());
    CHECK(ollamaBody["messages"].back()["images"].size() == 1);
    CHECK(buildThrows(ollama, makeImageRequest("ollama", "llama3:8b")));

    // Empty image bytes are rejected before a payload is built.
    Request emptyImage = makeImageRequest("openai", "gpt-4o");
    emptyImage.images[0].bytes.clear();
    CHECK(buildThrows(openai, emptyImage));
}

void testConnectionEndpointMapping()
{
    section("phase9e: connection endpoints and status mapping");

    struct Case {
        const char* id;
        const char* host;
        const char* path;
        ConnectionAuth auth;
        bool requiresKey;
    };
    const Case cases[] = {
        { "openai", "api.openai.com", "/v1/models", ConnectionAuth::Bearer, true },
        { "groq", "api.groq.com", "/openai/v1/models", ConnectionAuth::Bearer, true },
        { "deepseek", "api.deepseek.com", "/models", ConnectionAuth::Bearer, true },
        { "z.ai", "api.z.ai", "/api/paas/v4/models", ConnectionAuth::Bearer, true },
        { "anthropic", "api.anthropic.com", "/v1/models", ConnectionAuth::AnthropicKey, true },
        { "gemini", "generativelanguage.googleapis.com", "/v1beta/models", ConnectionAuth::GoogleKey, true },
        { "ollama", "127.0.0.1", "/api/tags", ConnectionAuth::None, false },
    };
    for (const Case& entry : cases) {
        const ConnectionEndpoint endpoint = connectionEndpointFor(entry.id);
        CHECK(endpoint.valid);
        CHECK(endpoint.host == entry.host);
        CHECK(endpoint.path == entry.path);
        CHECK(endpoint.auth == entry.auth);
        CHECK(endpoint.requiresApiKey == entry.requiresKey);
    }
    CHECK(connectionEndpointFor("ollama").port == 11434);
    CHECK(!connectionEndpointFor("unknown-provider").valid);

    CHECK(classifyConnectionStatus(200).success);
    CHECK(classifyConnectionStatus(204).success);
    CHECK(!classifyConnectionStatus(401).success);
    CHECK(classifyConnectionStatus(401).message.find("Authentication") != std::string::npos);
    CHECK(!classifyConnectionStatus(403).success);
    CHECK(!classifyConnectionStatus(404).success);
    CHECK(!classifyConnectionStatus(429).success);
    CHECK(!classifyConnectionStatus(500).success);
    CHECK(!classifyConnectionStatus(0).success);
    CHECK(!classifyConnectionStatus(408).success);
    CHECK(classifyConnectionStatus(408).message.find("timed out") != std::string::npos);
    // User-facing messages never contain credentials.
    CHECK(classifyConnectionStatus(401).message.find("Bearer") == std::string::npos);
    CHECK(classifyConnectionStatus(0).message.find("sk-") == std::string::npos);
}

// ============================================================================
// Phase 9E Capture & Stability targeted tests
// ============================================================================

LRESULT CALLBACK StabilityTestWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_PAINT:
    case WM_PRINTCLIENT: {
        PAINTSTRUCT ps{};
        HDC dc = (msg == WM_PAINT)
            ? ::BeginPaint(hwnd, &ps)
            : reinterpret_cast<HDC>(wParam);
        RECT client{};
        ::GetClientRect(hwnd, &client);
        ::FillRect(dc, &client, static_cast<HBRUSH>(::GetStockObject(WHITE_BRUSH)));
        ::SetTextColor(dc, RGB(180, 40, 40));
        ::SetBkMode(dc, TRANSPARENT);
        ::Rectangle(dc, 8, 8, client.right - 8, client.bottom - 8);
        ::DrawTextW(dc, L"Answered stability test", -1, &client,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (msg == WM_PAINT) {
            ::EndPaint(hwnd, &ps);
        }
        return 0;
    }
    default:
        break;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

HWND createStabilityTestWindow()
{
    const HINSTANCE instance = ::GetModuleHandleW(nullptr);
    static const wchar_t* className = L"AnsweredStabilityTestWindow";
    WNDCLASSW wc{};
    wc.lpfnWndProc = StabilityTestWndProc;
    wc.hInstance = instance;
    wc.lpszClassName = className;
    wc.hCursor = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
    ::RegisterClassW(&wc); // repeated registration fails harmlessly
    return ::CreateWindowExW(0, className, L"Answered Stability Test",
                             WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 420, 320,
                             nullptr, nullptr, instance, nullptr);
}

void testWindowResolverEligibility()
{
    section("phase9e: external window eligibility");
    const uint32_t ownPid = currentProcessIdValue();

    WindowEligibility base;
    base.processId = ownPid + 1;
    base.width = 800;
    base.height = 600;
    CHECK(isEligibleExternalWindow(base, ownPid));

    WindowEligibility sameProcess = base;
    sameProcess.processId = ownPid;
    CHECK(!isEligibleExternalWindow(sameProcess, ownPid));

    WindowEligibility noProcess = base;
    noProcess.processId = 0;
    CHECK(!isEligibleExternalWindow(noProcess, ownPid));

    WindowEligibility hidden = base;
    hidden.visible = false;
    CHECK(!isEligibleExternalWindow(hidden, ownPid));

    WindowEligibility minimized = base;
    minimized.minimized = true;
    CHECK(!isEligibleExternalWindow(minimized, ownPid));

    WindowEligibility cloaked = base;
    cloaked.cloaked = true;
    CHECK(!isEligibleExternalWindow(cloaked, ownPid));

    WindowEligibility tool = base;
    tool.toolWindow = true;
    CHECK(!isEligibleExternalWindow(tool, ownPid));

    WindowEligibility owned = base;
    owned.ownedWithoutAppWindow = true;
    CHECK(!isEligibleExternalWindow(owned, ownPid));

    WindowEligibility untitled = base;
    untitled.hasTitle = false;
    CHECK(!isEligibleExternalWindow(untitled, ownPid));

    WindowEligibility zeroWidth = base;
    zeroWidth.width = 0;
    CHECK(!isEligibleExternalWindow(zeroWidth, ownPid));

    WindowEligibility zeroHeight = base;
    zeroHeight.height = 0;
    CHECK(!isEligibleExternalWindow(zeroHeight, ownPid));

    WindowEligibility noHandle = base;
    noHandle.hasHandle = false;
    CHECK(!isEligibleExternalWindow(noHandle, ownPid));

    // Multiple distinct external windows are all eligible.
    WindowEligibility second = base;
    second.processId = ownPid + 2;
    second.width = 1024;
    CHECK(isEligibleExternalWindow(base, ownPid));
    CHECK(isEligibleExternalWindow(second, ownPid));
}

void testWindowBoundsFallback()
{
    section("phase9e: window bounds resolution");

    RECT chosen{};
    CHECK(chooseWindowBounds(RECT{ 10, 20, 110, 220 }, true,
                             RECT{ 0, 0, 150, 260 }, &chosen));
    CHECK(chosen.left == 10 && chosen.top == 20 &&
          chosen.right == 110 && chosen.bottom == 220);

    CHECK(chooseWindowBounds(RECT{ 10, 20, 10, 220 }, true,
                             RECT{ 0, 0, 150, 260 }, &chosen));
    CHECK(chosen.right == 150 && chosen.bottom == 260);

    CHECK(chooseWindowBounds(RECT{ 0, 0, 0, 0 }, false,
                             RECT{ 5, 5, 50, 60 }, &chosen));
    CHECK(chosen.left == 5 && chosen.right == 50);

    CHECK(!chooseWindowBounds(RECT{ 0, 0, 0, 0 }, false,
                              RECT{ 0, 0, 0, 0 }, &chosen));
    CHECK(!chooseWindowBounds(RECT{ 10, 10, 20, 20 }, true,
                              RECT{ 0, 0, 10, 10 }, nullptr));
}

void testCapturePureHelpers()
{
    section("phase9e: capture helpers");

    std::vector<unsigned char> blank(8 * 8 * 4, 0);
    for (size_t i = 3; i < blank.size(); i += 4) {
        blank[i] = 255;
    }
    CHECK(isBlankBgra(blank.data(), 8, 8));
    std::vector<unsigned char> varied = blank;
    varied[4 * 10 + 0] = 200;
    CHECK(!isBlankBgra(varied.data(), 8, 8));
    CHECK(isBlankBgra(nullptr, 8, 8));

    int w = 0;
    int h = 0;
    fitCaptureSize(800, 600, 3840, 2160, &w, &h);
    CHECK(w == 800 && h == 600);
    fitCaptureSize(7680, 4320, 3840, 2160, &w, &h);
    CHECK(w == 3840 && h == 2160);
    fitCaptureSize(100, 1000, 400, 400, &w, &h);
    CHECK(w == 40 && h == 400);
    fitCaptureSize(0, 100, 400, 400, &w, &h);
    CHECK(w == 0 && h == 0);

    const std::vector<unsigned char> bgra(5 * 4 * 4, 128);
    const std::vector<unsigned char> png = encodePngInMemory(bgra, 5, 4);
    CHECK(!png.empty());
    CHECK(detectImageFormat(png) == ImageFormat::Png);
    CHECK(readImageDimensions(ImageFormat::Png, png, &w, &h));
    CHECK(w == 5 && h == 4);
}

void testInspectionBounded()
{
    section("phase9e: inspection bounds, formatting and sensitivity");

    InspectionLimits limits;
    limits.maxDepth = 3;
    limits.maxNodes = 5;
    limits.maxChars = 1000;
    InspectionAccumulator accumulator(limits);
    CHECK(accumulator.visit(0));
    CHECK(accumulator.visit(3));
    CHECK(!accumulator.visit(4)); // depth limit
    CHECK(accumulator.truncated());
    CHECK(accumulator.visit(1));
    CHECK(accumulator.visit(1));
    CHECK(accumulator.visit(1));
    CHECK(!accumulator.visit(1)); // node limit
    CHECK(accumulator.nodeCount() == 5);

    InspectionLimits smallChars;
    smallChars.maxChars = 10;
    InspectionAccumulator text(smallChars);
    CHECK(text.appendLine("12345"));  // 6 bytes including newline
    CHECK(!text.appendLine("67890"));
    CHECK(text.text().size() <= 10);
    CHECK(text.truncated());

    CHECK(controlTypeName(50004) == "Edit");
    CHECK(controlTypeName(50000) == "Button");
    CHECK(controlTypeName(123456) == "Control");

    CHECK(isSensitiveControlName("Edit", "Password", ""));
    CHECK(isSensitiveControlName("Edit", "", "passwordBox"));
    CHECK(isSensitiveControlName("Edit", "PIN", ""));
    CHECK(!isSensitiveControlName("Edit", "Search", "searchBox"));

    InspectionResult result;
    result.ok = true;
    result.sourceApplication = "notepad.exe";
    result.sourceTitle = "Untitled";
    result.width = 800;
    result.height = 600;
    result.timestampMs = 1234567890;
    result.nodesVisited = 12;
    result.truncated = true;
    result.text = "Edit \"Hello\"\n";
    const std::string formatted = formatInspectionText(result);
    CHECK(formatted.find("[SCREEN_INSPECT_START]") == 0);
    CHECK(formatted.find("[SCREEN_INSPECT_END]") != std::string::npos);
    CHECK(formatted.find("notepad.exe") != std::string::npos);
    CHECK(formatted.find("800 x 600") != std::string::npos);
    CHECK(formatted.find("Edit \"Hello\"") != std::string::npos);
}

void testExternalWindowEnumeration()
{
    section("phase9e: external enumeration excludes Answered windows");
    const HWND hwnd = createStabilityTestWindow();
    CHECK(hwnd != nullptr);
    if (hwnd == nullptr) {
        return;
    }
    const uint32_t ownPid = currentProcessIdValue();
    const std::vector<ExternalWindowInfo> windows =
        enumerateExternalWindows(ownPid, nullptr);
    bool foundOwn = false;
    bool allOtherProcesses = true;
    bool allValidEntries = true;
    for (const ExternalWindowInfo& entry : windows) {
        if (entry.handle == hwnd) {
            foundOwn = true;
        }
        if (entry.processId == ownPid) {
            allOtherProcesses = false;
        }
        if (entry.handle == nullptr || entry.width <= 0 || entry.height <= 0) {
            allValidEntries = false;
        }
    }
    CHECK(!foundOwn);
    CHECK(allOtherProcesses);
    CHECK(allValidEntries);
    CHECK(!currentProcessName().empty());
    ::DestroyWindow(hwnd);
}

void testCaptureAndResourceStress()
{
    section("phase9e: window capture, repeated runs and GDI cleanup");
    const HWND hwnd = createStabilityTestWindow();
    CHECK(hwnd != nullptr);
    if (hwnd == nullptr) {
        return;
    }
    ::ShowWindow(hwnd, SW_SHOWNA);
    ::UpdateWindow(hwnd);

    CHECK(!captureWindow(nullptr).ok);
    const HWND invalidWindow = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1234));
    CHECK(!captureWindow(invalidWindow).ok);

    // A failed capture never substitutes another window or returns pixels.
    const CaptureResult noWindow = captureWindow(nullptr);
    CHECK(!noWindow.ok);
    CHECK(noWindow.png.empty());
    CHECK(noWindow.bgra.empty());
    const CaptureResult badWindow = captureWindow(invalidWindow);
    CHECK(!badWindow.ok);
    CHECK(badWindow.png.empty());
    CHECK(badWindow.bgra.empty());

    const DWORD gdiBefore = ::GetGuiResources(::GetCurrentProcess(), GR_GDIOBJECTS);
    int successful = 0;
    for (int i = 0; i < 20; ++i) {
        const CaptureResult result = captureWindow(hwnd);
        CHECK(result.ok);
        if (!result.ok) {
            std::printf("capture error: %s\n", result.error.c_str());
            continue;
        }
        ++successful;
        CHECK(result.width > 0 && result.height > 0);
        CHECK(result.bgra.size() ==
              static_cast<size_t>(result.width) * static_cast<size_t>(result.height) * 4u);
        CHECK(!result.png.empty());
        CHECK(detectImageFormat(result.png) == ImageFormat::Png);
        int w = 0;
        int h = 0;
        CHECK(readImageDimensions(ImageFormat::Png, result.png, &w, &h));
        CHECK(w == result.width && h == result.height);
    }
    const DWORD gdiAfter = ::GetGuiResources(::GetCurrentProcess(), GR_GDIOBJECTS);
    CHECK(successful == 20);
    CHECK(gdiAfter <= gdiBefore + 2);

    ::ShowWindow(hwnd, SW_MINIMIZE);
    const CaptureResult minimized = captureWindow(hwnd);
    CHECK(!minimized.ok);
    CHECK(minimized.error.find("minimized") != std::string::npos);
    ::ShowWindow(hwnd, SW_RESTORE);

    ExternalWindowInfo stored;
    stored.handle = hwnd;
    ::DestroyWindow(hwnd);
    ExternalWindowInfo refreshed;
    std::string error;
    CHECK(!revalidateExternalWindow(stored, &refreshed, &error));
    CHECK(!error.empty());
}

void testInspectionIntegration()
{
    section("phase9e: UIAutomation inspection bounded and password-safe");
    const HWND hwnd = createStabilityTestWindow();
    CHECK(hwnd != nullptr);
    if (hwnd == nullptr) {
        return;
    }
    ::ShowWindow(hwnd, SW_SHOWNA);
    const HINSTANCE instance = ::GetModuleHandleW(nullptr);
    const HWND edit = ::CreateWindowExW(0, L"EDIT", L"Hello inspection text",
        WS_CHILD | WS_VISIBLE | ES_MULTILINE, 10, 40, 300, 80,
        hwnd, nullptr, instance, nullptr);
    const HWND password = ::CreateWindowExW(0, L"EDIT", L"secret123",
        WS_CHILD | WS_VISIBLE | ES_PASSWORD, 10, 140, 300, 30,
        hwnd, nullptr, instance, nullptr);
    CHECK(edit != nullptr);
    CHECK(password != nullptr);
    ::UpdateWindow(hwnd);

    const InspectionResult invalid = inspectWindow(nullptr);
    CHECK(!invalid.ok);
    CHECK(!invalid.error.empty());

    // UIA communicates with the target window, so run it on a worker while
    // this thread keeps pumping messages.
    auto inspectWithPump = [hwnd](const InspectionLimits& limits) {
        std::promise<InspectionResult> promise;
        std::future<InspectionResult> future = promise.get_future();
        std::thread worker([&promise, hwnd, limits]() {
            promise.set_value(inspectWindow(hwnd, limits));
        });
        while (future.wait_for(std::chrono::milliseconds(0)) !=
               std::future_status::ready) {
            MSG msg{};
            while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        InspectionResult result = future.get();
        worker.join();
        return result;
    };

    InspectionLimits limits;
    limits.timeoutMs = 3000;
    const InspectionResult result = inspectWithPump(limits);
    CHECK(result.ok);
    if (!result.ok) {
        std::printf("inspection error: %s\n", result.error.c_str());
    }
    CHECK(result.nodesVisited > 0);
    CHECK(result.text.find("Edit") != std::string::npos);
    CHECK(result.text.find("Hello inspection text") != std::string::npos);
    CHECK(result.text.find("secret123") == std::string::npos);
    CHECK(result.text.size() <= InspectionLimits{}.maxChars);

    InspectionLimits tight;
    tight.maxDepth = 1;
    tight.maxNodes = 2;
    tight.maxChars = 60;
    tight.timeoutMs = 3000;
    const InspectionResult bounded = inspectWithPump(tight);
    CHECK(bounded.ok);
    CHECK(bounded.nodesVisited <= 2);
    CHECK(bounded.text.size() <= 60);

    ::DestroyWindow(hwnd);
}

void testAsyncJobLifecycle()
{
    section("phase9e: background job polling and abandonment");
    AsyncJob<int> job;
    CHECK(!job.running());
    int value = 0;
    CHECK(!job.poll(&value));

    job.start([]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        return 42;
    });
    CHECK(job.running());
    CHECK(!job.poll(&value));

    const ULONGLONG deadline = nowMs() + 3000;
    bool finished = false;
    while (nowMs() < deadline) {
        if (job.poll(&value)) {
            finished = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(finished);
    CHECK(value == 42);
    CHECK(!job.running());

    // Abandoning a running job must not block or crash when it completes.
    job.start([]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        return 7;
    });
    CHECK(job.running());
    job.abandon();
    CHECK(!job.running());
    std::this_thread::sleep_for(std::chrono::milliseconds(150));

    // The job captures its arguments by value: a target HWND cannot be
    // replaced between submission and execution.
    AsyncJob<HWND> targetJob;
    const HWND expectedTarget = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x4321));
    targetJob.start([expectedTarget]() { return expectedTarget; });
    HWND receivedTarget = nullptr;
    const ULONGLONG targetDeadline = nowMs() + 3000;
    while (nowMs() < targetDeadline) {
        if (targetJob.poll(&receivedTarget)) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(receivedTarget == expectedTarget);

    // An exception in the worker is contained and reported.
    job.start([]() -> int { throw std::runtime_error("boom"); });
    bool failureSeen = false;
    const ULONGLONG failureDeadline = nowMs() + 3000;
    while (nowMs() < failureDeadline) {
        if (job.poll(&value)) {
            failureSeen = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(failureSeen);
    CHECK(job.lastFailure().find("boom") != std::string::npos);
}

void testAttachmentInMemory()
{
    section("phase9e: in-memory image and inspection attachments");
    AttachmentSet set;
    std::string error;

    const std::vector<unsigned char> png = makeTestPng(4, 3);
    AttachmentSet::InMemoryAttachment image;
    image.fileName = "snip_test.png";
    image.sourceLabel = "Notepad - Untitled";
    image.isImage = true;
    image.image.mimeType = "image/png";
    image.image.width = 4;
    image.image.height = 3;
    image.image.bytes = png;
    CHECK(set.addInMemory(image, &error));
    CHECK(set.size() == 1);
    CHECK(set.imageItems().size() == 1);
    CHECK(set.imageItems()[0]->image.bytes == png);
    CHECK(set.buildContext().find("DOC_START") == std::string::npos);
    CHECK(set.metadataSummary().find("snip_test.png") != std::string::npos);
    CHECK(set.metadataSummary().find("4x3") != std::string::npos);
    CHECK(!set.addInMemory(image, &error)); // duplicate

    AttachmentSet::InMemoryAttachment text;
    text.fileName = "inspect_test.txt";
    text.sourceLabel = "Notepad";
    text.text = "[SCREEN_INSPECT_START]\nEdit \"Hello\"\n[SCREEN_INSPECT_END]";
    CHECK(set.addInMemory(text, &error));
    CHECK(set.size() == 2);
    CHECK(set.buildContext().find("SCREEN_INSPECT_START") != std::string::npos);

    CHECK(set.remove(0));
    CHECK(set.size() == 1);
    CHECK(set.imageItems().empty());

    AttachmentSet::InMemoryAttachment invalid = image;
    invalid.fileName = "empty.png";
    invalid.image.bytes.clear();
    CHECK(!set.addInMemory(invalid, &error));

    ExtractionLimits limits;
    limits.maxAttachments = 1;
    AttachmentSet limited(limits);
    CHECK(limited.addInMemory(image, &error));
    CHECK(!limited.addInMemory(text, &error));

    ExtractionLimits textLimits;
    textLimits.maxTotalTextChars = 5;
    AttachmentSet textLimited(textLimits);
    AttachmentSet::InMemoryAttachment longText = text;
    longText.fileName = "long.txt";
    CHECK(!textLimited.addInMemory(longText, &error));
}

void testRequestImageConsistency()
{
    section("phase9e: image bytes survive the request pipeline");
    AttachmentSet set;
    const std::vector<unsigned char> png = makeTestPng(6, 5);
    AttachmentSet::InMemoryAttachment image;
    image.fileName = "snip_consistency.png";
    image.isImage = true;
    image.image.mimeType = "image/png";
    image.image.width = 6;
    image.image.height = 5;
    image.image.bytes = png;
    std::string error;
    CHECK(set.addInMemory(image, &error));

    Request request;
    request.providerId = "openai";
    request.model = "gpt-4o";
    request.messages.push_back(ChatMessage{ Role::User, "Describe" });
    for (const Attachment* item : set.imageItems()) {
        ImageAttachment attachment;
        attachment.mimeType = item->image.mimeType;
        attachment.width = item->image.width;
        attachment.height = item->image.height;
        attachment.bytes = item->image.bytes;
        request.images.push_back(std::move(attachment));
    }
    CHECK(request.images.size() == 1);
    CHECK(request.images[0].bytes == png);

    OpenAiProvider provider;
    const HttpRequest http = provider.buildRequest(request, "test-key");
    const nlohmann::json body = nlohmann::json::parse(http.body);
    const std::string url =
        body["messages"].back()["content"][1]["image_url"]["url"].get<std::string>();
    CHECK(url == imageDataUrl("image/png", png));
}

// ============================================================================
// Phase 9E: Interview Mode pure components & hotkey logic
// ============================================================================

void testTranscriptManager()
{
    section("phase9e: transcript partial/final handling");
    TranscriptManager transcript(3);
    transcript.addChunk(TranscriptChunk{ Speaker::Interviewer, "hel", false }, 1000);
    CHECK(transcript.size() == 1);
    CHECK(!transcript.entries()[0].isFinal);
    transcript.addChunk(TranscriptChunk{ Speaker::Interviewer, "hello", false }, 1100);
    CHECK(transcript.size() == 1);
    CHECK(transcript.entries()[0].text == "hello");
    transcript.addChunk(TranscriptChunk{ Speaker::Interviewer, "hello there", true }, 1200);
    CHECK(transcript.size() == 1);
    CHECK(transcript.entries()[0].isFinal);

    transcript.addChunk(TranscriptChunk{ Speaker::You, "my answer", true }, 1300);
    CHECK(transcript.size() == 2);
    CHECK(transcript.recentTextForSpeaker(Speaker::Interviewer, 100).find("Interviewer") !=
          std::string::npos);
    CHECK(transcript.recentTextForSpeaker(Speaker::You, 100).find("my answer") !=
          std::string::npos);
    CHECK(transcript.recentTextForSpeaker(Speaker::Interviewer, 100).find("my answer") ==
          std::string::npos);
    CHECK(transcript.recentText(1000).find("hello there") != std::string::npos);
    CHECK(transcript.recentText(20).size() <= 20);
    CHECK(transcript.fullText().find("my answer") != std::string::npos);

    // Overflow keeps the newest entries only.
    transcript.addChunk(TranscriptChunk{ Speaker::Interviewer, "third", true }, 1400);
    transcript.addChunk(TranscriptChunk{ Speaker::Interviewer, "fourth", true }, 1500);
    CHECK(transcript.size() == 3);
    CHECK(transcript.fullText().find("hello there") == std::string::npos);
    CHECK(transcript.fullText().find("fourth") != std::string::npos);
    CHECK(transcript.markLastQuestion(true));
    CHECK(transcript.entries().back().isQuestion);

    transcript.clear();
    CHECK(transcript.empty());
    CHECK(!transcript.markLastQuestion(true));
}

void testQuestionDetector()
{
    section("phase9e: interview question detection");
    CHECK(QuestionDetector::looksLikeQuestion("What is the time complexity?"));
    CHECK(QuestionDetector::looksLikeQuestion("Can you explain the CAP theorem"));
    CHECK(QuestionDetector::looksLikeQuestion("Tell me about a project you led"));
    CHECK(QuestionDetector::looksLikeQuestion("How would you design a cache"));
    CHECK(!QuestionDetector::looksLikeQuestion("The weather is nice today"));
    CHECK(QuestionDetector::lastQuestionSegment("I see. How would you design a cache?") ==
          "How would you design a cache?");
    CHECK(QuestionDetector::normalize("  Hello   WORLD ") == "hello world");

    QuestionDetector detector(QuestionDetectorConfig{ 1800, 8 });
    std::string question;
    const std::string first = "How would you design a cache?";
    CHECK(!detector.observe(first, 0, &question));
    CHECK(!detector.observe(first, 1000, &question)); // silence interval not reached
    CHECK(detector.observe(first, 2000, &question));
    CHECK(question.find("cache") != std::string::npos);
    CHECK(!detector.observe(first, 3000, &question)); // never twice

    const std::string second = "Tell me about a conflict you resolved.";
    CHECK(!detector.observe(second, 4000, &question));
    CHECK(detector.observe(second, 6000, &question));

    detector.reset();
    CHECK(!detector.observe(second, 7000, &question));
    CHECK(detector.observe(second, 9000, &question));
}

void testInterviewContext()
{
    section("phase9e: bounded interview context and prompts");

    InterviewProfile profile;
    profile.targetRole = "Senior C++ Engineer";
    profile.company = "Acme";
    profile.resume = std::string(10000, 'R');
    profile.jobDescription = std::string(10000, 'J');
    InterviewContextLimits limits;
    limits.maxFieldChars = 100;
    limits.maxProfileChars = 250;
    clampInterviewProfile(&profile, limits);
    CHECK(profile.resume.size() <= 100);
    CHECK(profile.jobDescription.size() <= 100);
    CHECK(profile.totalChars() <= 250);

    InterviewProfile basicProfile;
    basicProfile.targetRole = "Engineer";
    basicProfile.techStack = "C++";
    const std::string context = buildProfileContext(basicProfile, limits);
    CHECK(context.find("Target role") != std::string::npos);
    CHECK(context.find("Engineer") != std::string::npos);
    CHECK(context.find("Company") == std::string::npos); // empty fields omitted

    CHECK(estimateTokens("abcd") == 1);
    CHECK(estimateTokens("abcde") == 2);

    const std::string answerPrompt =
        buildAnswerPrompt(basicProfile, "Explain RAII", "Interviewer: hi", limits);
    CHECK(answerPrompt.find("Direct Answer / TL;DR") != std::string::npos);
    CHECK(answerPrompt.find("Key Points") != std::string::npos);
    CHECK(answerPrompt.find("Follow-up / Edge Case") != std::string::npos);
    CHECK(answerPrompt.find("Do not invent") != std::string::npos);
    CHECK(answerPrompt.find("Explain RAII") != std::string::npos);

    const std::string practice =
        buildPracticeQuestionPrompt(basicProfile, true, 2, "Previous question", limits);
    CHECK(practice.find("exactly one next question") != std::string::npos);
    CHECK(practice.find("behavioral") != std::string::npos);
    CHECK(practice.find("Previous question") != std::string::npos);

    const std::string evaluation = buildEvaluationPrompt(basicProfile, "Q?", "A!", limits);
    CHECK(evaluation.find("Q?") != std::string::npos);
    CHECK(evaluation.find("A!") != std::string::npos);
    CHECK(evaluation.find("Score") != std::string::npos);

    // UTF-8 truncation never leaves a lone continuation byte.
    InterviewProfile unicodeProfile;
    unicodeProfile.notes = "aaaa\xC3\xA9";
    InterviewContextLimits tight;
    tight.maxFieldChars = 5;
    clampInterviewProfile(&unicodeProfile, tight);
    CHECK(unicodeProfile.notes == "aaaa");
}

void testPcmConverter()
{
    section("phase9e: PCM conversion to 16 kHz mono");

    PcmConverter converter;
    converter.configure(48000, 2, true);
    const std::vector<float> stereo(4800 * 2, 0.5f);
    const std::vector<int16_t> out = converter.convertFloat(stereo.data(), 4800);
    CHECK(out.size() == 1600);
    CHECK(!out.empty() && out[0] == 16384);

    PcmConverter mono;
    mono.configure(16000, 2, true);
    const float frames[2] = { 1.0f, -1.0f }; // L + R average to zero
    const std::vector<int16_t> averaged = mono.convertFloat(frames, 1);
    CHECK(averaged.size() == 1);
    CHECK(averaged[0] == 0);

    CHECK(PcmConverter::clampToInt16(2.0f) == 32767);
    CHECK(PcmConverter::clampToInt16(-2.0f) == -32768);
    CHECK(PcmConverter::clampToInt16(0.0f) == 0);

    PcmConverter passthrough;
    passthrough.configure(16000, 1, false);
    const std::vector<int16_t> input(160, 1000);
    CHECK(passthrough.convertInt16(input.data(), input.size()).size() == 160);

    // Streaming continuity: two blocks produce the expected total.
    PcmConverter streaming;
    streaming.configure(48000, 1, true);
    const std::vector<float> block(480, 0.25f);
    const size_t first = streaming.convertFloat(block.data(), block.size()).size();
    const size_t second = streaming.convertFloat(block.data(), block.size()).size();
    CHECK(first + second == 320);
}

void testHotkeyBindingLogic()
{
    section("phase9e: hotkey validation, duplicates and formatting");

    std::string error;
    CHECK(!hotkeys::isValidCombination(0, MOD_CONTROL, &error));
    CHECK(!error.empty());
    CHECK(!hotkeys::isValidCombination('A', 0, &error));
    CHECK(hotkeys::isValidCombination(VK_F5, 0, &error));
    CHECK(!hotkeys::isValidCombination(VK_CONTROL, MOD_CONTROL, &error));
    CHECK(hotkeys::isValidCombination('A', MOD_CONTROL | MOD_ALT, &error));

    const std::vector<hotkeys::AssignedCombination> assigned = {
        { 1, { 'A', MOD_CONTROL | MOD_ALT }, true },
        { 2, { 'B', MOD_CONTROL }, true },
        { 3, { 'C', MOD_SHIFT }, false },
    };
    CHECK(hotkeys::findDuplicate(assigned, 4, { 'A', MOD_CONTROL | MOD_ALT }) == 1);
    CHECK(hotkeys::findDuplicate(assigned, 1, { 'A', MOD_CONTROL | MOD_ALT }) == 0);
    CHECK(hotkeys::findDuplicate(assigned, 4, { 'C', MOD_SHIFT }) == 0); // disabled
    CHECK(hotkeys::findDuplicate(assigned, 4, { 'Z', MOD_CONTROL }) == 0);

    CHECK(hotkeys::formatShortcut('A', MOD_CONTROL | MOD_ALT) == "Ctrl+Alt+A");
    CHECK(hotkeys::formatShortcut(VK_F5, MOD_SHIFT) == "Shift+F5");
    CHECK(hotkeys::formatShortcut(0, 0) == "(none)");
    CHECK(hotkeys::keyName(VK_SPACE) == "Space");
    CHECK(hotkeys::keyName(VK_RETURN) == "Enter");
}

void testDashboardModuleList()
{
    section("phase9e: consolidated dashboard modules");

    size_t count = 0;
    const DashboardModuleEntry* entries = dashboardModuleEntries(&count);
    CHECK(count == 8);

    const char* expected[] = { "System Info", "Platforms", "Compatibility",
                               "Processes", "Windows", "Network",
                               "Authentication", "Logs" };
    bool seen[8] = { false, false, false, false, false, false, false, false };
    for (size_t i = 0; i < count; ++i) {
        CHECK(entries[i].name != nullptr);
        CHECK(entries[i].description != nullptr);
        const int id = static_cast<int>(entries[i].id);
        CHECK(id >= 0 && id < 8);
        if (id >= 0 && id < 8) {
            CHECK(!seen[id]);
            seen[id] = true;
        }
        bool nameMatches = false;
        for (const char* name : expected) {
            if (std::string(entries[i].name) == name) {
                nameMatches = true;
            }
        }
        CHECK(nameMatches);
    }
    for (bool value : seen) {
        CHECK(value);
    }
}

// ============================================================================
// Phase 9E: audio device enumeration and speech worker lifecycle
// ============================================================================

void testAudioDeviceEnumeration()
{
    section("phase9e: audio device enumeration and error handling");

    const std::vector<AudioDeviceInfo> capture = AudioCaptureService::listCaptureDevices();
    const std::vector<AudioDeviceInfo> render = AudioCaptureService::listRenderDevices();

    int captureDefaults = 0;
    for (const AudioDeviceInfo& device : capture) {
        CHECK(!device.id.empty());
        CHECK(!device.name.empty());
        if (device.isDefault) {
            ++captureDefaults;
        }
    }
    int renderDefaults = 0;
    for (const AudioDeviceInfo& device : render) {
        CHECK(!device.id.empty());
        CHECK(!device.name.empty());
        if (device.isDefault) {
            ++renderDefaults;
        }
    }
    CHECK(captureDefaults <= 1);
    CHECK(renderDefaults <= 1);

    // Opening a nonexistent endpoint must fail with a message, never crash.
    AudioCaptureService service;
    AudioCaptureConfig config;
    config.microphoneDeviceId = "answered-test-invalid-device";
    config.captureMicrophone = true;
    config.captureSystemAudio = false;
    std::string error;
    const bool started = service.start(config,
        [](Speaker, const int16_t*, size_t) {}, &error);
    CHECK(!started);
    CHECK(!error.empty());
    service.stop();
    CHECK(!service.isRunning());
}

void testMoonshineWorkerProtocol()
{
    section("phase9e: speech worker lifecycle (protocol mock)");

    // The client protocol is tested with a mock worker; live Moonshine
    // transcription requires the package and model and is NOT TESTED here.
    if (std::system("python --version > nul 2>&1") != 0) {
        std::printf("SKIP: python is not available on PATH\n");
        return;
    }

    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() /
        ("answered_stt_" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    const fs::path script = dir / "mock_worker.py";
    const fs::path model = dir / "model";
    fs::create_directories(model);
    {
        std::ofstream out(script);
        out << "import sys, json, base64\n"
               "for line in sys.stdin:\n"
               "    msg = json.loads(line)\n"
               "    t = msg.get('type')\n"
               "    if t == 'hello':\n"
               "        print(json.dumps({'type':'ready','engine':'mock'}), flush=True)\n"
               "    elif t == 'audio':\n"
               "        n = len(base64.b64decode(msg.get('pcm16','')))\n"
               "        print(json.dumps({'type':'partial','speaker':msg.get('speaker'),'text':'partial '+str(n)}), flush=True)\n"
               "        print(json.dumps({'type':'final','speaker':msg.get('speaker'),'text':'final '+str(n)}), flush=True)\n"
               "    elif t == 'shutdown':\n"
               "        break\n";
    }

    MoonshineProvider::Config config;
    config.pythonExecutable = "python";
    config.workerScriptPath = script.string();
    config.modelPath = model.string();

    MoonshineProvider provider(config);
    std::string error;
    CHECK(provider.initialize(&error));
    CHECK(error.empty());
    CHECK(provider.available());
    CHECK(provider.status().local);

    const int16_t samples[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    provider.feedAudio(Speaker::Interviewer, samples, 8);

    std::vector<TranscriptChunk> chunks;
    const ULONGLONG deadline = nowMs() + 3000;
    while (nowMs() < deadline && chunks.size() < 2) {
        provider.poll(&chunks);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(chunks.size() >= 2);
    if (!chunks.empty()) {
        CHECK(chunks.back().speaker == Speaker::Interviewer);
        CHECK(chunks.back().isFinal);
        // 8 int16 samples = 16 bytes, echoed by the mock worker.
        CHECK(chunks.back().text.find("16") != std::string::npos);
    }

    provider.shutdown();
    CHECK(!provider.available());
    provider.shutdown(); // idempotent
    CHECK(!provider.available());

    // Missing worker script is a clean failure, not a crash.
    MoonshineProvider::Config missing;
    missing.workerScriptPath = (dir / "missing.py").string();
    missing.modelPath = model.string();
    MoonshineProvider broken(missing);
    std::string missingError;
    CHECK(!broken.initialize(&missingError));
    CHECK(!missingError.empty());
    CHECK(!broken.available());

    fs::remove_all(dir);
}

// ============================================================================
// Phase 9E: Audio engine, transcription and routing
// ============================================================================

void testWavWriter()
{
    section("phase9e: WAV encoding");
    const std::vector<int16_t> samples = { 0, 1, -1, 32767, -32768 };
    const std::vector<unsigned char> wav = makeWavPcm16(samples, 16000);
    CHECK(wav.size() == 44 + samples.size() * 2);
    CHECK(std::memcmp(wav.data(), "RIFF", 4) == 0);
    CHECK(std::memcmp(wav.data() + 8, "WAVE", 4) == 0);

    const WavInfo info = readWavInfo(wav);
    CHECK(info.valid);
    CHECK(info.sampleRate == 16000);
    CHECK(info.channels == 1);
    CHECK(info.bitsPerSample == 16);
    CHECK(info.dataBytes == samples.size() * 2);
    CHECK(info.riffSize == 36 + samples.size() * 2);

    const std::vector<unsigned char> empty = makeWavPcm16({}, 16000);
    CHECK(readWavInfo(empty).valid);
    CHECK(readWavInfo(empty).dataBytes == 0);

    std::vector<unsigned char> corrupt = wav;
    corrupt[0] = 'X';
    CHECK(!readWavInfo(corrupt).valid);
    CHECK(!readWavInfo(std::vector<unsigned char>{ 1, 2, 3 }).valid);
}

void testUtteranceSegmenter()
{
    section("phase9e: RMS utterance segmentation");

    SegmentationConfig config;
    config.silenceMs = 100;
    config.minSpeechMs = 50;
    config.energyThreshold = 0.01f;

    std::vector<int16_t> speech(1600, 16000); // 100 ms loud
    std::vector<int16_t> silence(3200, 0);    // 200 ms
    std::vector<Utterance> out;

    UtteranceSegmenter segmenter(config);
    segmenter.feed(speech.data(), speech.size(), 1000, &out);
    CHECK(out.empty());
    CHECK(segmenter.speaking());
    segmenter.feed(silence.data(), silence.size(), 1100, &out);
    CHECK(out.size() == 1);
    CHECK(!out.empty() && !out[0].samples.empty());
    CHECK(!out.empty() && out[0].endMs > out[0].startMs);
    CHECK(!segmenter.speaking());

    // Leading silence produces nothing.
    UtteranceSegmenter quiet(config);
    out.clear();
    quiet.feed(silence.data(), silence.size(), 0, &out);
    CHECK(out.empty());

    // A short blip is rejected by minSpeechMs.
    UtteranceSegmenter blip(config);
    out.clear();
    std::vector<int16_t> blipAudio(160, 16000); // 10 ms
    blip.feed(blipAudio.data(), blipAudio.size(), 0, &out);
    blip.feed(silence.data(), silence.size(), 10, &out);
    CHECK(out.empty());

    // Maximum utterance length caps the buffer.
    SegmentationConfig capped = config;
    capped.maxUtteranceMs = 200;
    capped.maxBufferSamples = 16000;
    UtteranceSegmenter longSegmenter(capped);
    out.clear();
    std::vector<int16_t> longSpeech(1600, 16000);
    uint64_t time = 0;
    for (int i = 0; i < 4; ++i) {
        longSegmenter.feed(longSpeech.data(), longSpeech.size(), time, &out);
        time += 100;
    }
    CHECK(!out.empty());
    CHECK(!out.empty() && out[0].samples.size() <= 16000);

    // Flush emits pending speech; discard drops it.
    UtteranceSegmenter flushing(config);
    out.clear();
    flushing.feed(speech.data(), speech.size(), 0, &out);
    CHECK(out.empty());
    flushing.flush(&out);
    CHECK(out.size() == 1);

    UtteranceSegmenter dropping(config);
    out.clear();
    dropping.feed(speech.data(), speech.size(), 0, &out);
    dropping.discard();
    dropping.flush(&out);
    CHECK(out.empty());

    // RMS
    CHECK(UtteranceSegmenter::rms(nullptr, 0) == 0.0);
    std::vector<int16_t> constant(100, 16384);
    const double rms = UtteranceSegmenter::rms(constant.data(), constant.size());
    CHECK(rms > 0.49 && rms < 0.51);

    // Two independent sources never share state (interviewer vs microphone).
    UtteranceSegmenter first(config);
    UtteranceSegmenter second(config);
    std::vector<Utterance> firstOut;
    std::vector<Utterance> secondOut;
    first.feed(speech.data(), speech.size(), 0, &firstOut);
    second.feed(silence.data(), silence.size(), 0, &secondOut);
    CHECK(firstOut.empty());
    CHECK(secondOut.empty());
    CHECK(first.speaking());
    CHECK(!second.speaking());
}

void testWhisperMultipartAndParsing()
{
    section("phase9e: whisper multipart body and response parsing");

    const std::vector<unsigned char> wav =
        makeWavPcm16(std::vector<int16_t>(16, 100), 16000);
    const std::string boundary = "testboundary";
    const std::string body =
        buildWhisperMultipart(boundary, "whisper-large-v3-turbo", "en", wav);
    CHECK(body.find("--testboundary") != std::string::npos);
    CHECK(body.find("name=\"model\"") != std::string::npos);
    CHECK(body.find("whisper-large-v3-turbo") != std::string::npos);
    CHECK(body.find("name=\"language\"") != std::string::npos);
    CHECK(body.find("filename=\"audio.wav\"") != std::string::npos);
    CHECK(body.find("Content-Type: audio/wav") != std::string::npos);
    CHECK(body.find(std::string(reinterpret_cast<const char*>(wav.data()),
                                wav.size())) != std::string::npos);
    const std::string terminator = "--testboundary--\r\n";
    CHECK(body.size() >= terminator.size());
    CHECK(body.compare(body.size() - terminator.size(), terminator.size(),
                       terminator) == 0);

    // Auto-detect omits the language field.
    const std::string autoBody =
        buildWhisperMultipart(boundary, "whisper-1", "", wav);
    CHECK(autoBody.find("name=\"language\"") == std::string::npos);

    // Language normalization.
    std::string note;
    CHECK(normalizeWhisperLanguage("en-IN", &note) == "en");
    CHECK(!note.empty());
    CHECK(normalizeWhisperLanguage("hi", &note) == "hi");
    CHECK(normalizeWhisperLanguage("", &note).empty());
    CHECK(normalizeWhisperLanguage("auto", &note).empty());

    // Response parsing and hallucination cleanup.
    std::string error;
    CHECK(parseWhisperResponse("{\"text\":\"Hello world\"}", &error) == "Hello world");
    CHECK(error.empty());
    CHECK(parseWhisperResponse("{\"text\":\"  Thank you.  \"}", &error).empty());
    CHECK(error.empty());
    CHECK(parseWhisperResponse("{\"text\":\"Yes.\"}", &error) == "Yes.");
    CHECK(parseWhisperResponse("{\"text\":\"[Music]\"}", &error).empty());
    CHECK(parseWhisperResponse("{\"text\":\"The [Music] answer\"}", &error) == "The answer");
    CHECK(parseWhisperResponse("not json", &error).empty());
    CHECK(!error.empty());
    error.clear();
    CHECK(parseWhisperResponse("{\"foo\":1}", &error).empty());
    CHECK(!error.empty());
}

void testTranscriptionProviderSelection()
{
    section("phase9e: transcription provider order and selection");

    const std::vector<TranscriptionProviderInfo> providers =
        whisperProviderCatalog(true, true, false);
    CHECK(providers.size() == 3);
    CHECK(providers[0].id == "groq");
    CHECK(providers[0].model == "whisper-large-v3-turbo");
    CHECK(providers[0].endpoint.find("groq.com") != std::string::npos);
    CHECK(providers[0].supported);
    CHECK(providers[1].id == "openai");
    CHECK(providers[1].model == "whisper-1");
    CHECK(providers[1].endpoint.find("openai.com") != std::string::npos);
    CHECK(providers[2].id == "gemini");
    CHECK(!providers[2].supported);
    CHECK(!providers[2].note.empty());

    std::vector<TranscriptionProviderInfo> configured = providers;
    CHECK(selectTranscriptionProvider(configured) == -1); // no credentials
    configured[0].hasCredential = true;
    CHECK(selectTranscriptionProvider(configured) == 0);
    CHECK(selectTranscriptionProvider(configured, 1) == -1);
    configured[1].hasCredential = true;
    CHECK(selectTranscriptionProvider(configured, 1) == 1);
    configured[0].enabled = false;
    CHECK(selectTranscriptionProvider(configured, 0) == 1);
    configured[1].enabled = false;
    CHECK(selectTranscriptionProvider(configured, 0) == -1);
    configured[2].hasCredential = true;
    CHECK(selectTranscriptionProvider(configured, 0) == -1); // Gemini unsupported
    CHECK(selectTranscriptionProvider(providers, 10) == -1);
}

void testAudioRoutingRules()
{
    section("phase9e: interviewer-only audio routing");

    CHECK(routing::isInterviewerRole(true, true, Speaker::Interviewer));
    CHECK(!routing::isInterviewerRole(true, true, Speaker::You));
    CHECK(routing::isInterviewerRole(false, true, Speaker::You));
    CHECK(!routing::isInterviewerRole(false, false, Speaker::You));

    std::string question;
    CHECK(routing::shouldSubmitQuestion(true, "Can you explain RAII?", "", &question));
    CHECK(question.find("RAII") != std::string::npos);
    CHECK(!routing::shouldSubmitQuestion(true, "The weather is nice.", "", &question));
    CHECK(!routing::shouldSubmitQuestion(false, "Can you explain RAII?", "", &question));

    const std::string normalized = QuestionDetector::normalize(question);
    CHECK(!routing::shouldSubmitQuestion(true, "Can you explain RAII?", normalized, &question));
    CHECK(routing::shouldSubmitQuestion(true, "Tell me about a project you led.",
                                        normalized, &question));
}

void testWhisperHttpWithMockServer()
{
    section("phase9e: whisper HTTP client against a local mock server");

    WhisperTranscriber transcriber(nullptr);
    TranscriptionRequest request;
    request.pcm.assign(1600, 8000); // 100 ms of audio
    request.language = "en";

    TranscriptionProviderInfo provider;
    provider.id = "mock";
    provider.name = "Mock Whisper";
    provider.model = "whisper-test";
    provider.supported = true;
    provider.enabled = true;

    {
        const std::string json = "{\"text\":\"Hello from mock\"}";
        const std::string response =
            "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
            std::to_string(json.size()) + "\r\nConnection: close\r\n\r\n" + json;
        TestServer server(TestServer::Mode::Script, response);
        CHECK(server.start());
        provider.endpoint = answered::to_utf8(server.url(L"/v1/audio/transcriptions"));
        ai::CancellationToken token;
        const TranscriptionResult result =
            transcriber.transcribeWith(provider, "test-key", request, token);
        CHECK(result.ok);
        CHECK(result.text == "Hello from mock");
        CHECK(result.provider == "mock");
        const std::string raw = server.lastRequest();
        CHECK(raw.find("multipart/form-data") != std::string::npos);
        CHECK(raw.find("Authorization: Bearer test-key") != std::string::npos);
    }
    {
        TestServer server(TestServer::Mode::Script,
            "HTTP/1.1 401 Unauthorized\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        CHECK(server.start());
        provider.endpoint = answered::to_utf8(server.url(L"/v1/audio/transcriptions"));
        ai::CancellationToken token;
        const TranscriptionResult result =
            transcriber.transcribeWith(provider, "bad-key", request, token);
        CHECK(!result.ok);
        CHECK(result.authFailure);
        CHECK(!result.retryable);
        CHECK(result.httpStatus == 401);
    }
    {
        TestServer server(TestServer::Mode::Script,
            "HTTP/1.1 429 Too Many Requests\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        CHECK(server.start());
        provider.endpoint = answered::to_utf8(server.url(L"/v1/audio/transcriptions"));
        ai::CancellationToken token;
        const TranscriptionResult result =
            transcriber.transcribeWith(provider, "test-key", request, token);
        CHECK(!result.ok);
        CHECK(result.retryable);
        CHECK(result.httpStatus == 429);
    }
    {
        TestServer server(TestServer::Mode::Script,
            "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 9\r\nConnection: close\r\n\r\nnot-json!");
        CHECK(server.start());
        provider.endpoint = answered::to_utf8(server.url(L"/v1/audio/transcriptions"));
        ai::CancellationToken token;
        const TranscriptionResult result =
            transcriber.transcribeWith(provider, "test-key", request, token);
        CHECK(!result.ok);
        CHECK(result.retryable);
    }
    {
        // Unreachable server: retryable network error.
        provider.endpoint = "http://127.0.0.1:1/v1/audio/transcriptions";
        ai::CancellationToken token;
        const TranscriptionResult result =
            transcriber.transcribeWith(provider, "test-key", request, token);
        CHECK(!result.ok);
        CHECK(result.retryable);
    }
    {
        // Cancellation during a stalled response.
        TestServer server(TestServer::Mode::Hang);
        CHECK(server.start());
        provider.endpoint = answered::to_utf8(server.url(L"/v1/audio/transcriptions"));
        auto token = std::make_shared<ai::CancellationToken>();
        std::optional<TranscriptionResult> result;
        std::thread worker([&]() {
            result = transcriber.transcribeWith(provider, "test-key", request, *token);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        token->cancel();
        worker.join();
        CHECK(result.has_value());
        CHECK(!result.has_value() || !result->ok);
    }
}

void testAudioAndHotkeySettingsPersistence()
{
    section("phase9e: audio and hotkey settings persistence");

    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() /
        ("answered_settings_" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);

    {
        ConfigManager config;
        CHECK(config.initializeAt(dir));
        config.setSetting(L"audio.two_source", L"0");
        config.setSetting(L"audio.silence_ms", L"2500");
        config.setSetting(L"audio.language", L"en-IN");
        config.setSetting(L"audio.microphone_device", L"mic-123");
        config.setSetting(L"hotkey.open_browser.vk", L"66");
        config.setSetting(L"hotkey.open_browser.mods", L"3");
    }
    {
        ConfigManager reloaded;
        CHECK(reloaded.initializeAt(dir));
        CHECK(reloaded.getSetting(L"audio.two_source", L"1") == L"0");
        CHECK(reloaded.getSetting(L"audio.silence_ms", L"1800") == L"2500");
        CHECK(reloaded.getSetting(L"audio.language", L"") == L"en-IN");
        CHECK(reloaded.getSetting(L"audio.microphone_device", L"") == L"mic-123");
        CHECK(reloaded.getSetting(L"hotkey.open_browser.vk", L"0") == L"66");
        CHECK(reloaded.getSetting(L"hotkey.open_browser.mods", L"0") == L"3");
    }
    fs::remove_all(dir);
}

} // namespace

// Main
int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    WSADATA wsaData{};
    WSAStartup(MAKEWORD(2, 2), &wsaData);
    testEngineStreaming(); testWorkerDoesNotBlock(); testDuplicateSubmission();
    testCancellation(); testMissingCredential(); testUnknownProvider();
    testLateEventsAreSeparated(); testShutdownJoinsWorker();

    testHttpStreaming(); testHttpNotFound(); testHttpNetworkFailure();
    testHttpTimeout(); testHttpCancellation();

    testCredentials(); testSseFramer(); testConversationManager();
    testConversationMessages(); testConversationStreamingPersistence();
    testConversationPersistenceFailure(); testConversationSearch();
    testConversationSummaries(); testConversationDeleteActive();
    testSevenProviderRegistration(); testConversationExport();

    testOpenAiRequestConstruction(); testOpenAiStreaming();
    testOpenAiHttpErrors(); testOpenAiInvalidResponses();
    testOpenAiTimeout(); testOpenAiCancellation(); testOpenAiMissingCredential();

    testGroqRequestConstruction(); testGroqStreaming();
    testGroqHttpErrors(); testGroqProviderSwitching();
    testGroqCancellation(); testGroqTimeout(); testGroqMissingCredential();

    // Phase 9E productivity features.
    testPinArchiveFlags(); testSummaryApi();
    testConversationAiSelection(); testEngineLastUsage();

    // Phase 9E-Fix: budget planning, immediate ordering, AI persistence.
    testContextPlanBudget(); testPinArchiveImmediateOrdering();
    testConversationAiPersistence();

    // Phase 9F-B: settings architecture and profile manager.
    testConfigManagerFresh(); testConfigManagerUnversionedMigration();
    testConfigManagerValidation(); testConfigManagerPreservesUnknownFields();
    testConfigManagerFutureSchema(); testConfigManagerBackupRecovery();
    testAiProfileManager();

    // Phase 9F-D: personalization management.
    testPersonalizationContext();

    // Phase 9F-C: AI defaults, validation and effective settings.
    testAiSettingsResolution(); testAiDefaultsPersistence();
    testConversationGenerationOverrides();

    // Phase 9F-E: appearance settings and shared style scaling.
    testAppearanceSettingsPersistence(); testStyleScaling();

    // Phase 9F-F: configuration integrity and provider registry.
    testUnknownKeyIntegrity(); testAtomicSaveFailure();
    testProviderRegistryIntegrity();

    // Phase 9E: capture geometry/flow, image pipeline, provider image
    // serialization and connection endpoint mapping.
    testCaptureGeometry(); testCaptureFlowState();
    testImageDataParsing(); testPngEncoder(); testBase64Encoding();
    testImageAttachmentPipeline(); testProviderImageCapabilities();
    testProviderImageSerialization(); testConnectionEndpointMapping();

    // Phase 9E Capture & Stability: external windows, in-memory capture,
    // UIAutomation bounds, background jobs and resource cleanup.
    testWindowResolverEligibility(); testWindowBoundsFallback();
    testCapturePureHelpers(); testInspectionBounded();
    testExternalWindowEnumeration(); testCaptureAndResourceStress();
    testInspectionIntegration(); testAsyncJobLifecycle();
    testAttachmentInMemory(); testRequestImageConsistency();

    // Phase 9E: Interview Mode pure components and hotkey logic.
    testTranscriptManager(); testQuestionDetector(); testInterviewContext();
    testPcmConverter(); testHotkeyBindingLogic(); testDashboardModuleList();
    testAudioDeviceEnumeration(); testMoonshineWorkerProtocol();

    // Phase 9E: audio engine, transcription and routing.
    testWavWriter(); testUtteranceSegmenter();
    testWhisperMultipartAndParsing(); testTranscriptionProviderSelection();
    testAudioRoutingRules(); testWhisperHttpWithMockServer();
    testAudioAndHotkeySettingsPersistence();

    printf("\n=== Test Results ===\n");
    printf("Checks: %d\n", g_checks);
    printf("Failures: %d\n", g_failures);
    WSACleanup();
    return g_failures > 0 ? 1 : 0;
}
