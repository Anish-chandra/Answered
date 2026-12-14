#pragma once

#include <cstddef>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/AiProfile.h"

namespace answered {

// Owns the profile collection and the active profile id. Application creates
// one long-lived instance; AssistantUI only reads snapshots and submits edits.
//
// All methods are thread-safe. A request takes a value snapshot of the active
// profile before submission, so switching profiles while a generation is in
// flight cannot mutate the request that is already running.
class AiProfileManager
{
public:
    // Persists the complete profile collection plus the active id. Returns
    // false when the write failed.
    using PersistFn = std::function<bool(const nlohmann::json& profiles,
                                         const std::string& activeId)>;

    AiProfileManager() = default;

    // `storedProfiles` is the previous JSON array (or null/missing). Invalid
    // entries are skipped and built-ins are repaired/restored. When `persist`
    // is provided and the stored state had to be normalized, the normalized
    // state is written back immediately.
    void initialize(const nlohmann::json& storedProfiles,
                    const std::string& activeProfileId,
                    PersistFn persist);

    bool isInitialized() const;

    // Copies of the current state; safe to hold after the lock is released.
    std::vector<AiProfile> profiles() const;
    std::optional<AiProfile> find(const std::string& id) const;
    std::optional<AiProfile> activeProfile() const;
    std::string activeProfileId() const;

    nlohmann::json profilesJson() const;

    // Structural load warning (for example "some stored profiles were
    // invalid"). Never contains profile content.
    std::string lastWarning() const;

    bool createProfile(const AiProfile& draft, std::string* newId,
                       std::string* error);
    bool updateProfile(const std::string& id, const AiProfile& draft,
                       std::string* error);
    bool deleteProfile(const std::string& id, std::string* error);
    bool resetBuiltInProfile(const std::string& id, std::string* error);
    bool setActiveProfile(const std::string& id, std::string* error);

private:
    bool persistLocked();
    nlohmann::json profilesJsonLocked() const;
    size_t indexOfLocked(const std::string& id) const;

    mutable std::mutex m_mutex;
    std::vector<AiProfile> m_profiles;
    std::string m_activeId;
    PersistFn m_persist;
    std::string m_warning;
    bool m_initialized{false};
};

} // namespace answered
