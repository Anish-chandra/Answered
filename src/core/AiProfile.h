#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace answered {

// Provider-independent AI profile. A profile shapes the system instructions
// that are sent with every request; it never contains credentials or secrets.
struct AiProfile {
    std::string id;
    std::string name;
    std::string description;
    std::string targetRole;
    std::string background;
    std::string skills;
    std::string resumeText;
    std::string systemInstructions;
    bool builtIn{false};
    uint64_t createdAt{0};
    uint64_t updatedAt{0};
};

// Fields are bounded so a malformed or pasted-oversize profile cannot make
// request construction unbounded. Validation rejects oversize values with a
// clear message; nothing is silently truncated at save time.
inline constexpr size_t kAiProfileFieldLimit = 12000;
inline constexpr size_t kAiProfileTotalLimit = 40000;
inline constexpr size_t kAiProfileNameLimit = 120;

// Normalizes line endings and removes characters that cannot be part of a
// valid prompt (NUL and C0 controls other than tab/newline). Trims outer
// whitespace only; meaningful internal content is preserved.
std::string normalizeAiProfileText(const std::string& value);

// Trims outer whitespace without other normalization.
std::string trimAiProfileText(const std::string& value);

// Validates a draft. The id may be empty (a new profile receives one on save).
// Returns false and fills `error` with a user-facing message on failure.
bool validateAiProfile(const AiProfile& profile, std::string* error);

// True for the protected built-in ids.
bool isBuiltInAiProfileId(const std::string& id);

// Canonical built-in profiles. Used both for first-run initialization and for
// the safe "reset to default" action.
std::vector<AiProfile> createBuiltInAiProfiles();
bool canonicalBuiltInAiProfile(const std::string& id, AiProfile* profile);

// Generates a unique custom profile id.
std::string makeAiProfileId();

uint64_t aiProfileNowMs();

nlohmann::json aiProfileToJson(const AiProfile& profile);

// Parses one stored profile defensively. Returns false for entries that cannot
// be used (non-object, missing/unsafe id). Field-type errors fall back to empty
// strings rather than throwing.
bool aiProfileFromJson(const nlohmann::json& json, AiProfile* profile);

} // namespace answered
