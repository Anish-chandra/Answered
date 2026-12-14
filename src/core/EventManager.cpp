#include "pch.h"
#include "EventManager.h"

#include <mutex>

namespace answered {

void EventManager::initialize()
{
    m_isInitialized = true;
    Logger::get().info("EventManager initialized");
}

void EventManager::shutdown()
{
    m_isInitialized = false;
    Logger::get().info("EventManager shutdown");
}

bool EventManager::isInitialized() const
{
    return m_isInitialized;
}

void EventManager::post(const std::string& eventName)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_events.push_back(eventName);
    Logger::get().debug("Event posted: " + eventName);
}

std::vector<std::string> EventManager::getEvents(const std::string& filter) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::string> filtered;
    for (const auto& event : m_events) {
        if (filter.empty() || event.find(filter) != std::string::npos) {
            filtered.push_back(event);
        }
    }
    return filtered;
}

} // namespace answered