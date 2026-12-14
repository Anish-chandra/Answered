#include "core/AiProfileManager.h"

#include <algorithm>
#include <set>
#include <utility>

namespace answered {

namespace {

void normalizeInPlace(AiProfile& profile)
{
    profile.name = normalizeAiProfileText(profile.name);
    profile.description = normalizeAiProfileText(profile.description);
    profile.targetRole = normalizeAiProfileText(profile.targetRole);
    profile.background = normalizeAiProfileText(profile.background);
    profile.skills = normalizeAiProfileText(profile.skills);
    profile.resumeText = normalizeAiProfileText(profile.resumeText);
    profile.systemInstructions = normalizeAiProfileText(profile.systemInstructions);
}

int builtInRank(const std::string& id)
{
    if (id == "builtin-general") {
        return 0;
    }
    if (id == "builtin-technical") {
        return 1;
    }
    if (id == "builtin-interview") {
        return 2;
    }
    return 100;
}

void failWith(std::string* error, const char* message)
{
    if (error != nullptr) {
        *error = message;
    }
}

} // namespace

void AiProfileManager::initialize(const nlohmann::json& storedProfiles,
                                  const std::string& activeProfileId,
                                  PersistFn persist)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    m_persist = std::move(persist);
    m_profiles.clear();
    m_activeId = activeProfileId;
    m_warning.clear();

    bool changed = false;
    size_t invalidEntries = 0;

    if (storedProfiles.is_array()) {
        std::set<std::string> seenIds;
        for (const nlohmann::json& entry : storedProfiles) {
            AiProfile profile;
            if (!aiProfileFromJson(entry, &profile)) {
                ++invalidEntries;
                continue;
            }
            if (!seenIds.insert(profile.id).second) {
                ++invalidEntries;
                continue;
            }

            if (profile.builtIn && profile.name.empty()) {
                AiProfile canonical;
                if (canonicalBuiltInAiProfile(profile.id, &canonical)) {
                    profile = canonical;
                    changed = true;
                }
            }

            if (profile.createdAt == 0 || profile.updatedAt == 0) {
                const uint64_t now = aiProfileNowMs();
                if (profile.createdAt == 0) {
                    profile.createdAt = now;
                }
                if (profile.updatedAt == 0) {
                    profile.updatedAt = profile.createdAt;
                }
                changed = true;
            }

            profile.builtIn = isBuiltInAiProfileId(profile.id);
            m_profiles.push_back(std::move(profile));
        }
    } else if (!storedProfiles.is_null() && !storedProfiles.empty()) {
        m_warning = "Stored profile data was not a valid list; built-in defaults were restored.";
        changed = true;
    }

    // Built-in profiles are mandatory. Missing ones are restored from the
    // canonical templates; edits to existing built-ins are preserved.
    const std::vector<AiProfile> canonical = createBuiltInAiProfiles();
    for (const AiProfile& builtIn : canonical) {
        const size_t index = indexOfLocked(builtIn.id);
        if (index == static_cast<size_t>(-1)) {
            m_profiles.push_back(builtIn);
            changed = true;
        } else if (m_profiles[index].name.empty()) {
            m_profiles[index] = builtIn;
            changed = true;
        }
    }

    if (m_profiles.empty()) {
        m_profiles = canonical;
        changed = true;
    }

    if (invalidEntries > 0) {
        m_warning = std::to_string(invalidEntries) +
            " stored profile entr" + (invalidEntries == 1 ? "y" : "ies") +
            " could not be loaded and was skipped.";
    }

    // Stable ordering: built-ins in their documented order, then custom
    // profiles by creation time.
    std::stable_sort(m_profiles.begin(), m_profiles.end(),
        [](const AiProfile& left, const AiProfile& right) {
            const int leftRank = builtInRank(left.id);
            const int rightRank = builtInRank(right.id);
            if (leftRank != rightRank) {
                return leftRank < rightRank;
            }
            if (left.builtIn != right.builtIn) {
                return left.builtIn;
            }
            return left.createdAt < right.createdAt;
        });

    if (indexOfLocked(m_activeId) == static_cast<size_t>(-1)) {
        const size_t general = indexOfLocked("builtin-general");
        if (general != static_cast<size_t>(-1)) {
            m_activeId = m_profiles[general].id;
        } else {
            m_activeId = m_profiles.front().id;
        }
        changed = true;
    }

    m_initialized = true;

    if (changed && m_persist) {
        if (!persistLocked()) {
            if (!m_warning.empty()) {
                m_warning += " ";
            }
            m_warning += "The normalized profile list could not be saved.";
        }
    }
}

bool AiProfileManager::isInitialized() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_initialized;
}

size_t AiProfileManager::indexOfLocked(const std::string& id) const
{
    for (size_t i = 0; i < m_profiles.size(); ++i) {
        if (m_profiles[i].id == id) {
            return i;
        }
    }
    return static_cast<size_t>(-1);
}

std::vector<AiProfile> AiProfileManager::profiles() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_profiles;
}

std::optional<AiProfile> AiProfileManager::find(const std::string& id) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const size_t index = indexOfLocked(id);
    if (index == static_cast<size_t>(-1)) {
        return std::nullopt;
    }
    return m_profiles[index];
}

std::optional<AiProfile> AiProfileManager::activeProfile() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const size_t index = indexOfLocked(m_activeId);
    if (index == static_cast<size_t>(-1)) {
        return std::nullopt;
    }
    return m_profiles[index];
}

std::string AiProfileManager::activeProfileId() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_activeId;
}

nlohmann::json AiProfileManager::profilesJsonLocked() const
{
    nlohmann::json array = nlohmann::json::array();
    for (const AiProfile& profile : m_profiles) {
        array.push_back(aiProfileToJson(profile));
    }
    return array;
}

nlohmann::json AiProfileManager::profilesJson() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return profilesJsonLocked();
}

std::string AiProfileManager::lastWarning() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_warning;
}

bool AiProfileManager::persistLocked()
{
    if (!m_persist) {
        return true;
    }
    try {
        return m_persist(profilesJsonLocked(), m_activeId);
    } catch (...) {
        return false;
    }
}

bool AiProfileManager::createProfile(const AiProfile& draft, std::string* newId,
                                     std::string* error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    AiProfile profile = draft;
    profile.id = makeAiProfileId();
    profile.builtIn = false;
    normalizeInPlace(profile);

    std::string validationError;
    if (!validateAiProfile(profile, &validationError)) {
        if (error != nullptr) {
            *error = validationError;
        }
        return false;
    }

    const uint64_t now = aiProfileNowMs();
    profile.createdAt = now;
    profile.updatedAt = now;

    const std::vector<AiProfile> previousProfiles = m_profiles;
    const std::string previousActive = m_activeId;
    m_profiles.push_back(profile);

    if (!persistLocked()) {
        m_profiles = previousProfiles;
        m_activeId = previousActive;
        failWith(error, "Could not save the new profile to disk.");
        return false;
    }

    if (newId != nullptr) {
        *newId = profile.id;
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

bool AiProfileManager::updateProfile(const std::string& id, const AiProfile& draft,
                                     std::string* error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    const size_t index = indexOfLocked(id);
    if (index == static_cast<size_t>(-1)) {
        failWith(error, "The profile no longer exists.");
        return false;
    }

    AiProfile profile = draft;
    profile.id = id;
    profile.builtIn = isBuiltInAiProfileId(id);
    profile.createdAt = m_profiles[index].createdAt;
    normalizeInPlace(profile);

    std::string validationError;
    if (!validateAiProfile(profile, &validationError)) {
        if (error != nullptr) {
            *error = validationError;
        }
        return false;
    }

    profile.updatedAt = aiProfileNowMs();
    if (profile.createdAt == 0) {
        profile.createdAt = profile.updatedAt;
    }

    const std::vector<AiProfile> previousProfiles = m_profiles;
    const std::string previousActive = m_activeId;
    m_profiles[index] = profile;

    if (!persistLocked()) {
        m_profiles = previousProfiles;
        m_activeId = previousActive;
        failWith(error, "Could not save the profile changes to disk.");
        return false;
    }

    if (error != nullptr) {
        error->clear();
    }
    return true;
}

bool AiProfileManager::deleteProfile(const std::string& id, std::string* error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    const size_t index = indexOfLocked(id);
    if (index == static_cast<size_t>(-1)) {
        failWith(error, "The profile no longer exists.");
        return false;
    }
    if (m_profiles[index].builtIn || isBuiltInAiProfileId(id)) {
        failWith(error, "Built-in profiles cannot be deleted. Use Reset to default instead.");
        return false;
    }

    const std::vector<AiProfile> previousProfiles = m_profiles;
    const std::string previousActive = m_activeId;

    m_profiles.erase(m_profiles.begin() + static_cast<std::ptrdiff_t>(index));
    if (m_activeId == id) {
        const size_t general = indexOfLocked("builtin-general");
        m_activeId = general != static_cast<size_t>(-1)
            ? m_profiles[general].id
            : (m_profiles.empty() ? std::string() : m_profiles.front().id);
    }

    if (!persistLocked()) {
        m_profiles = previousProfiles;
        m_activeId = previousActive;
        failWith(error, "Could not save the deletion to disk.");
        return false;
    }

    if (error != nullptr) {
        error->clear();
    }
    return true;
}

bool AiProfileManager::resetBuiltInProfile(const std::string& id, std::string* error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    const size_t index = indexOfLocked(id);
    if (index == static_cast<size_t>(-1)) {
        failWith(error, "The profile no longer exists.");
        return false;
    }
    AiProfile canonical;
    if (!canonicalBuiltInAiProfile(id, &canonical)) {
        failWith(error, "Only built-in profiles can be reset to their defaults.");
        return false;
    }

    const std::vector<AiProfile> previousProfiles = m_profiles;
    const std::string previousActive = m_activeId;

    canonical.createdAt = m_profiles[index].createdAt != 0
        ? m_profiles[index].createdAt
        : aiProfileNowMs();
    canonical.updatedAt = aiProfileNowMs();
    m_profiles[index] = canonical;

    if (!persistLocked()) {
        m_profiles = previousProfiles;
        m_activeId = previousActive;
        failWith(error, "Could not save the reset profile to disk.");
        return false;
    }

    if (error != nullptr) {
        error->clear();
    }
    return true;
}

bool AiProfileManager::setActiveProfile(const std::string& id, std::string* error)
{
    std::lock_guard<std::mutex> lock(m_mutex);

    if (indexOfLocked(id) == static_cast<size_t>(-1)) {
        failWith(error, "The selected profile no longer exists.");
        return false;
    }

    const std::string previousActive = m_activeId;
    m_activeId = id;

    if (!persistLocked()) {
        m_activeId = previousActive;
        failWith(error, "Could not save the active profile selection.");
        return false;
    }

    if (error != nullptr) {
        error->clear();
    }
    return true;
}

} // namespace answered
