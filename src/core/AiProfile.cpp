#include "core/AiProfile.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <set>

namespace answered {

namespace {

std::string readString(const nlohmann::json& object, const char* key)
{
    if (!object.contains(key) || !object[key].is_string()) {
        return {};
    }
    return object[key].get<std::string>();
}

bool isSafeProfileId(const std::string& id)
{
    if (id.empty() || id.size() > 128) {
        return false;
    }
    for (unsigned char ch : id) {
        const bool allowed = std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.';
        if (!allowed) {
            return false;
        }
    }
    return true;
}

AiProfile makeBuiltIn(const char* id, const char* name, const char* description,
                      const char* role, const char* background, const char* skills,
                      const char* instructions)
{
    AiProfile profile;
    profile.id = id;
    profile.name = name;
    profile.description = description;
    profile.targetRole = role;
    profile.background = background;
    profile.skills = skills;
    profile.systemInstructions = instructions;
    profile.builtIn = true;
    profile.createdAt = aiProfileNowMs();
    profile.updatedAt = profile.createdAt;
    return profile;
}

} // namespace

std::string trimAiProfileText(const std::string& value)
{
    size_t start = 0;
    while (start < value.size() &&
           std::isspace(static_cast<unsigned char>(value[start]))) {
        ++start;
    }
    size_t end = value.size();
    while (end > start &&
           std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return value.substr(start, end - start);
}

std::string normalizeAiProfileText(const std::string& value)
{
    std::string result;
    result.reserve(value.size());
    for (unsigned char ch : value) {
        if (ch == '\r') {
            // Drop CR; CRLF becomes LF and a lone CR is not meaningful.
            continue;
        }
        if (ch == '\0') {
            continue;
        }
        if (ch < 0x20 && ch != '\n' && ch != '\t') {
            continue;
        }
        result.push_back(static_cast<char>(ch));
    }
    return trimAiProfileText(result);
}

uint64_t aiProfileNowMs()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
}

std::string makeAiProfileId()
{
    static std::atomic<uint64_t> counter{0};
    const uint64_t now = aiProfileNowMs();
    const uint64_t sequence = counter.fetch_add(1, std::memory_order_relaxed);
    return "custom-" + std::to_string(now) + "-" + std::to_string(sequence);
}

bool isBuiltInAiProfileId(const std::string& id)
{
    return id == "builtin-general" || id == "builtin-technical" ||
        id == "builtin-interview";
}

bool validateAiProfile(const AiProfile& profile, std::string* error)
{
    auto fail = [error](const std::string& message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };

    const std::string name = trimAiProfileText(profile.name);
    if (name.empty()) {
        return fail("Profile name is required.");
    }
    if (name.size() > kAiProfileNameLimit) {
        return fail("Profile name is too long (maximum " +
            std::to_string(kAiProfileNameLimit) + " characters).");
    }

    struct Field {
        const char* label;
        const std::string* value;
    };
    const Field fields[] = {
        { "Description", &profile.description },
        { "Target role", &profile.targetRole },
        { "Background and experience", &profile.background },
        { "Key skills", &profile.skills },
        { "Resume or experience text", &profile.resumeText },
        { "Custom system instructions", &profile.systemInstructions },
    };

    size_t total = name.size();
    for (const Field& field : fields) {
        if (field.value->size() > kAiProfileFieldLimit) {
            return fail(std::string(field.label) + " is too long (maximum " +
                std::to_string(kAiProfileFieldLimit) + " characters).");
        }
        total += field.value->size();
    }
    if (total > kAiProfileTotalLimit) {
        return fail("The profile is too large (maximum " +
            std::to_string(kAiProfileTotalLimit) + " characters in total).");
    }

    if (profile.id.empty()) {
        return true;
    }
    if (!isSafeProfileId(profile.id)) {
        return fail("The profile id is invalid.");
    }
    return true;
}

std::vector<AiProfile> createBuiltInAiProfiles()
{
    return {
        makeBuiltIn(
            "builtin-general",
            "General Assistant",
            "General-purpose assistance with clear, accurate, helpful answers.",
            "General assistant",
            "You help with everyday questions, writing, planning, summarization "
            "and explanation. Adapt your depth to the user's request.",
            "Clear communication; research; summarization; planning; problem solving",
            "Be concise, accurate and helpful. Ask a short clarifying question when "
            "the request is genuinely ambiguous. State uncertainty honestly and "
            "never invent facts, sources or actions."),
        makeBuiltIn(
            "builtin-technical",
            "Technical Assistant",
            "Programming, debugging, software architecture and technical explanation.",
            "Software engineer and technical mentor",
            "You have broad experience across programming languages, debugging, "
            "software architecture, code review and technical teaching.",
            "C++; Python; debugging; algorithms; data structures; software "
            "architecture; system design; code review",
            "Prefer correct, practical examples and runnable code. Explain the "
            "reasoning and trade-offs, including failure modes and edge cases. "
            "Do not invent APIs or library behavior; say when something depends "
            "on the environment, version or configuration."),
        makeBuiltIn(
            "builtin-interview",
            "Interview Preparation",
            "Technical interview preparation across fundamentals, coding and design.",
            "Technical interview coach",
            "You prepare candidates for software engineering interviews, covering "
            "data structures and algorithms, C++, object-oriented programming, "
            "DBMS, operating systems, networking and system design.",
            "Data structures and algorithms; C++; OOP; DBMS; operating systems; "
            "networking; system design; complexity analysis; interview strategy",
            "Give interview-oriented explanations: define the concept, show a "
            "small practical example, state complexity or trade-offs, and suggest "
            "likely follow-up questions. Encourage structured answers and explain "
            "what an interviewer is looking for."),
    };
}

bool canonicalBuiltInAiProfile(const std::string& id, AiProfile* profile)
{
    const std::vector<AiProfile> builtIns = createBuiltInAiProfiles();
    for (const AiProfile& candidate : builtIns) {
        if (candidate.id == id) {
            if (profile != nullptr) {
                *profile = candidate;
            }
            return true;
        }
    }
    return false;
}

nlohmann::json aiProfileToJson(const AiProfile& profile)
{
    nlohmann::json json;
    json["id"] = profile.id;
    json["name"] = profile.name;
    json["description"] = profile.description;
    json["target_role"] = profile.targetRole;
    json["background"] = profile.background;
    json["skills"] = profile.skills;
    json["resume_text"] = profile.resumeText;
    json["system_instructions"] = profile.systemInstructions;
    json["built_in"] = profile.builtIn;
    json["created_at"] = profile.createdAt;
    json["updated_at"] = profile.updatedAt;
    return json;
}

bool aiProfileFromJson(const nlohmann::json& json, AiProfile* profile)
{
    if (!json.is_object() || profile == nullptr) {
        return false;
    }

    AiProfile parsed;
    parsed.id = readString(json, "id");
    if (!isSafeProfileId(parsed.id)) {
        return false;
    }
    parsed.name = readString(json, "name");
    parsed.description = readString(json, "description");
    parsed.targetRole = readString(json, "target_role");
    parsed.background = readString(json, "background");
    parsed.skills = readString(json, "skills");
    parsed.resumeText = readString(json, "resume_text");
    parsed.systemInstructions = readString(json, "system_instructions");
    parsed.builtIn = isBuiltInAiProfileId(parsed.id);

    if (json.contains("created_at") && json["created_at"].is_number_unsigned()) {
        parsed.createdAt = json["created_at"].get<uint64_t>();
    } else if (json.contains("created_at") && json["created_at"].is_number_integer()) {
        const auto value = json["created_at"].get<int64_t>();
        parsed.createdAt = value > 0 ? static_cast<uint64_t>(value) : 0;
    }
    if (json.contains("updated_at") && json["updated_at"].is_number_unsigned()) {
        parsed.updatedAt = json["updated_at"].get<uint64_t>();
    } else if (json.contains("updated_at") && json["updated_at"].is_number_integer()) {
        const auto value = json["updated_at"].get<int64_t>();
        parsed.updatedAt = value > 0 ? static_cast<uint64_t>(value) : 0;
    }

    // A stored built-in without content is repaired by the manager from the
    // canonical template; a nameless custom profile cannot be selected in the
    // UI, so it is treated as unusable rather than silently renamed.
    if (parsed.name.empty() && !parsed.builtIn) {
        return false;
    }

    *profile = std::move(parsed);
    return true;
}

} // namespace answered
