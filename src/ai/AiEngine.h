#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "ai/AiCredentials.h"
#include "ai/AiProviderRegistry.h"
#include "ai/AiTypes.h"

namespace answered::ai {

// Token usage from the last completed request, for the UI usage display.
struct LastUsage {
    int promptTokens{0};
    int completionTokens{0};
    int totalTokens{0};
};

// Asynchronous, provider-independent AI request engine.
//
// Owned by Application. One dedicated worker thread executes one request at a
// time; the UI thread submits requests, cancels them and drains ordered
// streaming events with pollEvents(). The worker never touches ImGui or UI
// objects - it only enqueues data.
class AiEngine
{
public:
    AiEngine();
    ~AiEngine();

    AiEngine(const AiEngine&) = delete;
    AiEngine& operator=(const AiEngine&) = delete;

    bool initialize();
    void shutdown();
    bool isInitialized() const;

    ProviderRegistry& registry() { return m_registry; }
    const ProviderRegistry& registry() const { return m_registry; }
    CredentialStore& credentials() { return m_credentials; }

    // Returns the request ID, or 0 when rejected (busy, uninitialized or
    // shutting down). The request is executed asynchronously.
    uint64_t submit(Request request);

    // Cooperative cancellation of the given request (no-op when it is no
    // longer active).
    void cancel(uint64_t requestId);

    // UI thread: returns and removes all queued events in order.
    std::vector<StreamEvent> pollEvents();

    bool isBusy() const;
    uint64_t activeRequestId() const;

    // Usage of the most recently completed request (Phase 9E display).
    LastUsage lastUsage() const;

private:
    class EngineSink;

    void pushEvent(StreamEvent event);
    void workerLoop();
    void execute(const Request& request);
    void emitError(uint64_t requestId, ErrorInfo error);
    void emitCancelled(uint64_t requestId);

    ProviderRegistry m_registry;
    CredentialStore m_credentials;

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<Request> m_queue;
    std::vector<StreamEvent> m_events;
    std::thread m_worker;
    bool m_running{false};
    bool m_stopRequested{false};
    uint64_t m_activeId{0};
    std::shared_ptr<CancellationToken> m_activeToken;
    LastUsage m_lastUsage;
};

} // namespace answered::ai
