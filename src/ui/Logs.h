#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace answered {

// Live view of the application log file. Reads and parses the file on a
// background thread and publishes bounded batches to the UI thread.
class Logs
{
public:
    Logs() = default;
    ~Logs();

    Logs(const Logs&) = delete;
    Logs& operator=(const Logs&) = delete;

    void initialize();
    void shutdown();
    void render();

private:
    struct Entry {
        std::string timestamp;
        std::string level;
        std::string message;
        int severity{1}; // 0=debug, 1=info, 2=warning, 3=error, 4=other
    };

    struct Update {
        bool reset{false};
        std::vector<Entry> entries;
        std::string error;
        bool fileAvailable{false};
        bool statusKnown{false};
    };

    struct FileState {
        bool initialized{false};
        std::uint64_t offset{0};
        std::uint32_t volumeSerial{0};
        std::uint32_t fileIndexHigh{0};
        std::uint32_t fileIndexLow{0};
        std::string header;
    };

    void workerLoop();
    void pollFile(bool forceReload);
    bool postUpdate(Update&& update);
    void drainUpdates();
    void applyUpdate(Update&& update);

    void requestRefresh();
    void setPaused(bool paused);
    void clearFilters();
    void clearView();
    void scrollToLatest();

    bool matchesFilters(const Entry& entry) const;
    void renderToolbar();
    void renderStatus(std::size_t visibleCount);
    void renderEntries(const std::vector<const Entry*>& visible);

    // UI state, owned by the main thread.
    std::vector<Entry> m_entries;
    char m_search[256]{};
    std::string m_searchLower;
    bool m_levels[4]{true, true, true, true};
    bool m_autoScroll{true};
    bool m_scrollToBottom{false};
    bool m_paused{false};
    std::string m_error;
    bool m_fileAvailable{false};
    bool m_statusKnown{false};

    // Worker file-tracking state. Only touched by the worker thread.
    std::string m_logPath;
    FileState m_fileState;
    std::string m_lastPostedError;
    bool m_lastPostedAvailable{false};
    bool m_lastPostedStatusKnown{false};

    // Worker lifecycle and update delivery.
    std::thread m_worker;
    std::mutex m_workerMutex;
    std::condition_variable m_workerCv;
    std::atomic<bool> m_stopRequested{false};
    std::atomic<bool> m_pausedWorker{false};
    std::atomic<bool> m_refreshRequested{true};
    bool m_workerStarted{false};

    std::mutex m_updatesMutex;
    std::deque<Update> m_updates;
};

} // namespace answered
