#include "pch.h"
#include "ai/AiEngine.h"

#include <windows.h>

#include <algorithm>
#include <exception>
#include <string>
#include <utility>

#include "ai/AiHttp.h"
#include "ai/AiProvider.h"
#include "core/Utf8.h"

namespace answered::ai {

// ---------------------------------------------------------------------------
// CancellationToken
// ---------------------------------------------------------------------------

bool CancellationToken::isCancelled() const
{
    return m_cancelled.load(std::memory_order_acquire);
}

void CancellationToken::cancel()
{
    m_cancelled.store(true, std::memory_order_release);
}

namespace {

uint64_t nextRequestId()
{
    static std::atomic<uint64_t> counter{1};
    return counter.fetch_add(1, std::memory_order_relaxed);
}

StreamEvent makeStartedEvent(uint64_t requestId, const std::string& providerId,
                             const std::string& model)
{
    StreamEvent event;
    event.type = StreamEvent::Type::Started;
    event.requestId = requestId;
    event.started.providerId = providerId;
    event.started.model = model;
    return event;
}

StreamEvent makeErrorEvent(uint64_t requestId, const ErrorInfo& info)
{
    StreamEvent event;
    event.type = StreamEvent::Type::Error;
    event.requestId = requestId;
    event.error.error.category = info.category;
    event.error.error.httpStatus = info.httpStatus;
    event.error.error.detail = info.detail;
    event.error.error.userMessage = info.userMessage;
    event.error.error.retryable = info.retryable;
    event.error.error.providerCode = info.providerCode;
    return event;
}

StreamEvent makeCancelledEvent(uint64_t requestId)
{
    StreamEvent event;
    event.type = StreamEvent::Type::Cancelled;
    event.requestId = requestId;
    event.cancelled.requestId = requestId;
    return event;
}

bool isTerminal(const StreamEvent& event)
{
    return event.type == StreamEvent::Type::Completed ||
        event.type == StreamEvent::Type::Error ||
        event.type == StreamEvent::Type::Cancelled;
}

std::string findContentType(const HttpResponseHead& head)
{
    for (const HttpHeader& header : head.headers) {
        if (header.name.size() == 12) {
            static const wchar_t kContentType[] = L"content-type";
            bool match = true;
            for (size_t i = 0; i < 12; ++i) {
                wchar_t left = header.name[i];
                if (left >= L'A' && left <= L'Z') {
                    left = static_cast<wchar_t>(left - L'A' + L'a');
                }
                if (left != kContentType[i]) {
                    match = false;
                    break;
                }
            }
            if (match) {
                return answered::to_utf8(header.value);
            }
        }
    }
    return {};
}

} // namespace

// ---------------------------------------------------------------------------
// EngineSink
// ---------------------------------------------------------------------------

// Sink handed to providers on the worker thread. It stamps the request ID and
// enqueues the event; it never touches UI state.
class AiEngine::EngineSink : public EventSink
{
public:
    EngineSink(AiEngine& engine, uint64_t requestId, CancellationToken& token)
        : m_engine(engine)
        , m_requestId(requestId)
        , m_token(token)
    {
    }

    void emit(uint64_t requestId, StreamEvent event) override
    {
        (void)requestId; // the engine is authoritative for the request ID
        setEventRequestId(event, m_requestId);
        m_engine.pushEvent(std::move(event));
    }

    bool isCancelled() const override { return m_token.isCancelled(); }

private:
    AiEngine& m_engine;
    uint64_t m_requestId;
    CancellationToken& m_token;
};

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

AiEngine::AiEngine() = default;

AiEngine::~AiEngine()
{
    shutdown();
}

bool AiEngine::initialize()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_running) {
        return true;
    }
    m_stopRequested = false;
    m_running = true;
    m_worker = std::thread(&AiEngine::workerLoop, this);
    return true;
}

void AiEngine::shutdown()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_running) {
            return;
        }
        m_stopRequested = true;
        if (m_activeToken) {
            m_activeToken->cancel();
        }
    }
    m_cv.notify_all();

    if (m_worker.joinable()) {
        m_worker.join();
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    m_running = false;
    m_activeId = 0;
    m_activeToken.reset();
    m_queue.clear();
}

bool AiEngine::isInitialized() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_running;
}

// ---------------------------------------------------------------------------
// Submission and events
// ---------------------------------------------------------------------------

uint64_t AiEngine::submit(Request request)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_running || m_stopRequested) {
        return 0;
    }
    if (m_activeId != 0 || !m_queue.empty()) {
        return 0;
    }

    const uint64_t requestId = nextRequestId();
    request.id = requestId;

    std::shared_ptr<CancellationToken> token = std::make_shared<CancellationToken>();
    request.cancellation = token;

    m_activeId = requestId;
    m_activeToken = std::move(token);
    m_queue.push_back(std::move(request));
    m_cv.notify_one();
    return requestId;
}

void AiEngine::cancel(uint64_t requestId)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (requestId == 0) {
        return;
    }
    if (requestId == m_activeId && m_activeToken) {
        m_activeToken->cancel();
        return;
    }
    for (Request& queued : m_queue) {
        if (queued.id == requestId && queued.cancellation) {
            queued.cancellation->cancel();
            return;
        }
    }
}

std::vector<StreamEvent> AiEngine::pollEvents()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<StreamEvent> events;
    events.swap(m_events);
    return events;
}

bool AiEngine::isBusy() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_activeId != 0;
}

uint64_t AiEngine::activeRequestId() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_activeId;
}

LastUsage AiEngine::lastUsage() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_lastUsage;
}

void AiEngine::pushEvent(StreamEvent event)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    // Phase 9E: remember token usage from the last completed request so the
    // Assistant UI can display it.
    if (event.type == StreamEvent::Type::Completed) {
        m_lastUsage.totalTokens = event.completed.totalTokens;
    }
    m_events.push_back(std::move(event));
}

// ---------------------------------------------------------------------------
// Worker
// ---------------------------------------------------------------------------

void AiEngine::workerLoop()
{
    for (;;) {
        Request request;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_cv.wait(lock, [this] { return m_stopRequested || !m_queue.empty(); });
            if (m_stopRequested) {
                break;
            }
            if (m_queue.empty()) {
                continue;
            }
            request = std::move(m_queue.front());
            m_queue.pop_front();
        }

        try {
            execute(request);
        } catch (const std::exception& error) {
            // No exception may escape the worker thread: an uncaught one
            // terminates the whole process.
            ErrorInfo info;
            info.category = ErrorCategory::Internal;
            info.detail = error.what();
            info.userMessage = "The request failed unexpectedly.";
            emitError(request.id, std::move(info));
        } catch (...) {
            ErrorInfo info;
            info.category = ErrorCategory::Internal;
            info.detail = "Unknown worker exception";
            info.userMessage = "The request failed unexpectedly.";
            emitError(request.id, std::move(info));
        }

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_activeId = 0;
            m_activeToken.reset();
        }
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    m_activeId = 0;
    m_activeToken.reset();
}

void AiEngine::emitError(uint64_t requestId, ErrorInfo error)
{
    pushEvent(makeErrorEvent(requestId, error));
}

void AiEngine::emitCancelled(uint64_t requestId)
{
    pushEvent(makeCancelledEvent(requestId));
}

void AiEngine::execute(const Request& request)
{
    Provider* provider = m_registry.find(request.providerId);
    if (provider == nullptr) {
        ErrorInfo error;
        error.category = ErrorCategory::Internal;
        error.detail = "Unknown provider '" + request.providerId + "'";
        error.userMessage = "The selected provider is not available.";
        emitError(request.id, std::move(error));
        return;
    }

    std::string apiKey;
    if (provider->requiresApiKey()) {
        apiKey = m_credentials.load(request.providerId);
        if (apiKey.empty()) {
            ErrorInfo error;
            error.category = ErrorCategory::MissingApiKey;
            error.detail = "No API key is stored for provider '" + request.providerId + "'";
            error.userMessage = "Add an API key for this provider before sending a message.";
            emitError(request.id, std::move(error));
            return;
        }
    }

    std::shared_ptr<CancellationToken> token = request.cancellation;
    if (!token) {
        token = std::make_shared<CancellationToken>();
    }

    EngineSink sink(*this, request.id, *token);

    // Providers that can run locally (the test mock, and future on-device
    // providers) emit their own Started/terminal events.
    try {
        if (provider->executeLocally(request, sink, *token)) {
            return;
        }
    } catch (const std::exception& error) {
        ErrorInfo info;
        info.category = ErrorCategory::Provider;
        info.detail = error.what();
        info.userMessage = "The provider failed to run the request.";
        emitError(request.id, std::move(info));
        return;
    } catch (...) {
        ErrorInfo info;
        info.category = ErrorCategory::Provider;
        info.detail = "Unknown provider exception";
        info.userMessage = "The provider failed to run the request.";
        emitError(request.id, std::move(info));
        return;
    }

    HttpRequest httpRequest;
    std::unique_ptr<StreamSession> session;
    try {
        httpRequest = provider->buildRequest(request, apiKey);
        session = provider->createSession(request);
    } catch (const std::exception& error) {
        ErrorInfo info;
        info.category = ErrorCategory::Provider;
        info.detail = error.what();
        info.userMessage = "The request could not be built. Check the selected model.";
        emitError(request.id, std::move(info));
        return;
    }

    if (!session) {
        ErrorInfo info;
        info.category = ErrorCategory::Internal;
        info.detail = "Provider returned no stream session";
        info.userMessage = "The provider could not start a response.";
        emitError(request.id, std::move(info));
        return;
    }

    pushEvent(makeStartedEvent(request.id, provider->id(), request.model));

    std::vector<StreamEvent> pending;
    bool terminalEmitted = false;
    auto flush = [&]() {
        for (StreamEvent& event : pending) {
            if (isTerminal(event)) {
                terminalEmitted = true;
            }
            sink.emit(request.id, std::move(event));
        }
        pending.clear();
    };

    int status = 0;
    std::string errorBody;
    constexpr size_t kMaxErrorBody = 64 * 1024;

    const HttpHeadCallback onHead = [&](const HttpResponseHead& head) {
        status = head.status;
        if (status >= 200 && status < 300) {
            session->onResponseHead(status, findContentType(head), pending);
            flush();
        }
        return true;
    };

    const HttpDataCallback onData = [&](std::string_view chunk) {
        if (token->isCancelled()) {
            return false;
        }
        if (status >= 400) {
            if (errorBody.size() < kMaxErrorBody) {
                const size_t room = kMaxErrorBody - errorBody.size();
                errorBody.append(chunk.data(), std::min(chunk.size(), room));
            }
            return true;
        }
        session->onData(chunk, pending);
        flush();
        return true;
    };

    HttpTimeouts timeouts;
    if (request.timeoutMs > 0) {
        timeouts.receiveMs = request.timeoutMs;
    }

    const HttpResult result = HttpClient::perform(httpRequest, *token, timeouts,
        onHead, onData);

    if (result.outcome == HttpOutcome::Cancelled) {
        emitCancelled(request.id);
        return;
    }

    if (result.outcome == HttpOutcome::TimedOut) {
        session->onTransportError(ErrorCategory::Timeout, result.message, pending);
        flush();
        return;
    }

    if (result.outcome == HttpOutcome::NetworkError ||
        result.outcome == HttpOutcome::InvalidRequest) {
        session->onTransportError(ErrorCategory::Network, result.message, pending);
        flush();
        return;
    }

    if (status >= 400) {
        session->onHttpError(status, errorBody, pending);
        flush();
        return;
    }

    session->onComplete(pending);
    flush();

    // Defensive: make sure the UI always observes a terminal event.
    if (!terminalEmitted) {
        ErrorInfo info;
        info.category = ErrorCategory::Provider;
        info.detail = "The provider stream ended without a terminal event";
        info.userMessage = "The provider response ended unexpectedly.";
        emitError(request.id, std::move(info));
    }
}

} // namespace answered::ai
