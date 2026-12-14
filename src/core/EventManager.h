#pragma once

#include <string>
#include <vector>
#include <mutex>

namespace answered {

class EventManager
{
public:
    EventManager() = default;
    virtual ~EventManager() = default;

    static EventManager& get()
    {
        static EventManager instance;
        return instance;
    }

    void initialize();
    void shutdown();
    bool isInitialized() const;

    void post(const std::string& eventName);
    std::vector<std::string> getEvents(const std::string& filter = "") const;

private:
    bool m_isInitialized{false};
    mutable std::mutex m_mutex;
    std::vector<std::string> m_events;
};

} // namespace answered