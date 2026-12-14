#include "ai/SystemPromptBuilder.h"

#include "core/AiProfile.h"

namespace answered {

namespace {

// Returns the longest prefix of `value` that ends on a UTF-8 sequence boundary
// and fits in `limit` bytes. Malformed bytes are treated as single-byte units.
std::string truncateUtf8(const std::string& value, size_t limit)
{
    if (value.size() <= limit) {
        return value;
    }

    size_t validEnd = 0;
    size_t index = 0;
    while (index < value.size()) {
        const unsigned char lead = static_cast<unsigned char>(value[index]);
        size_t length = 1;
        if ((lead & 0x80) == 0x00) {
            length = 1;
        } else if ((lead & 0xE0) == 0xC0) {
            length = 2;
        } else if ((lead & 0xF0) == 0xE0) {
            length = 3;
        } else if ((lead & 0xF8) == 0xF0) {
            length = 4;
        }
        if (index + length > value.size()) {
            break;
        }
        if (index + length > limit) {
            break;
        }
        index += length;
        validEnd = index;
    }
    return value.substr(0, validEnd);
}

} // namespace

std::string SystemPromptBuilder::defaultInstruction()
{
    return
        "You are Answered, an AI assistant running on the user's Windows "
        "desktop. Follow the active profile below where it applies. Be accurate "
        "and honest: if you are unsure or lack information, say so. Never claim "
        "to have performed actions you did not perform.\n";
}

std::string SystemPromptBuilder::build(const AiProfile* profile)
{
    std::string result = defaultInstruction();
    if (profile == nullptr) {
        return result;
    }

    result += "\n=== ACTIVE PROFILE ===\n";
    const std::string closing = "\n=== END ACTIVE PROFILE ===\n";

    auto appendField = [&result, &closing](const std::string& label,
                                           const std::string& rawValue) {
        std::string value = normalizeAiProfileText(rawValue);
        if (value.empty()) {
            return;
        }

        bool truncated = false;
        if (value.size() > kMaxFieldChars) {
            value = truncateUtf8(value, kMaxFieldChars);
            truncated = true;
        }

        std::string block = label + "\n" + value + "\n";
        if (truncated) {
            block += "[This profile field was truncated to the prompt limit.]\n";
        }
        block += "\n";

        if (result.size() + block.size() + closing.size() > kMaxPromptChars) {
            const std::string marker = "[Additional profile content was omitted "
                "because the system prompt limit was reached.]\n";
            if (result.size() + marker.size() + closing.size() <= kMaxPromptChars) {
                result += marker;
            }
            return;
        }
        result += block;
    };

    appendField("Name", profile->name);
    appendField("Description", profile->description);
    appendField("Target role", profile->targetRole);
    appendField("Background and experience", profile->background);
    appendField("Key skills", profile->skills);
    appendField("Resume / experience text", profile->resumeText);
    appendField("Custom system instructions", profile->systemInstructions);

    result += closing;
    return result;
}

} // namespace answered
