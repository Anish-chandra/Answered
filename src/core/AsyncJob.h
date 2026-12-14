#pragma once

// One short-lived background job with a poll-based result.
//
// Why not std::async: destroying a std::future blocks until the task ends. A
// capture of an unresponsive external window (PrintWindow sends messages into
// another process) could block the UI thread for an unbounded time at
// shutdown. Here the worker owns the shared state through a shared_ptr, so
// abandoning a hung job never accesses freed UI objects and never blocks the
// render loop. The detached worker touches only its own state and exits when
// the OS call eventually returns.
//
// Exceptions are contained: they are stored as a failure message and the job
// still completes instead of terminating the process.

#include <atomic>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace answered {

template <typename Result>
class AsyncJob
{
public:
    struct SharedState
    {
        std::mutex mutex;
        std::optional<Result> result;
        std::string failure;
        std::atomic<bool> done{false};
    };

    AsyncJob() = default;
    ~AsyncJob() { abandon(); }

    AsyncJob(const AsyncJob&) = delete;
    AsyncJob& operator=(const AsyncJob&) = delete;

    template <typename Work>
    void start(Work&& work)
    {
        abandon();
        auto state = std::make_shared<SharedState>();
        m_state = state;
        m_lastFailure.clear();
        try {
            m_thread = std::thread([state, work = std::forward<Work>(work)]() mutable {
                try {
                    Result result = work();
                    std::lock_guard<std::mutex> lock(state->mutex);
                    state->result = std::move(result);
                } catch (const std::exception& error) {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    state->failure = error.what();
                } catch (...) {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    state->failure = "Unknown background error";
                }
                state->done.store(true, std::memory_order_release);
            });
        } catch (...) {
            // Thread creation can fail under resource pressure; report "not
            // running" instead of throwing into the UI.
            m_state.reset();
        }
    }

    bool running() const
    {
        return m_state != nullptr &&
               !m_state->done.load(std::memory_order_acquire);
    }

    // Returns true when the job finished. Joins the worker and hands back the
    // result (if any) and the failure message.
    bool poll(Result* out)
    {
        if (m_state == nullptr ||
            !m_state->done.load(std::memory_order_acquire)) {
            return false;
        }
        if (m_thread.joinable()) {
            m_thread.join();
        }
        {
            std::lock_guard<std::mutex> lock(m_state->mutex);
            m_lastFailure = m_state->failure;
            if (out != nullptr && m_state->result.has_value()) {
                *out = std::move(m_state->result.value());
            }
        }
        m_state.reset();
        return true;
    }

    // Failure message of the last polled job ("" when it succeeded).
    const std::string& lastFailure() const { return m_lastFailure; }

    // Stops waiting without blocking. A finished worker is joined; a hung one
    // is detached and cleans itself up later.
    void abandon()
    {
        if (m_thread.joinable()) {
            if (m_state != nullptr &&
                m_state->done.load(std::memory_order_acquire)) {
                m_thread.join();
            } else {
                m_thread.detach();
            }
        }
        m_state.reset();
    }

private:
    std::shared_ptr<SharedState> m_state;
    std::thread m_thread;
    std::string m_lastFailure;
};

} // namespace answered
