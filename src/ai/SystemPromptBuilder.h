#pragma once

#include <cstddef>
#include <string>

namespace answered {

struct AiProfile;

// Builds the provider-independent system instructions from the selected
// profile. Providers never see profile-specific formatting decisions: they
// receive the finished string through Request::systemInstructions.
//
// The output always begins with the application's safe default instruction,
// even when no profile is available or a profile is partially empty.
class SystemPromptBuilder
{
public:
    static constexpr size_t kMaxPromptChars = 32768;
    static constexpr size_t kMaxFieldChars = 8192;

    static std::string defaultInstruction();

    // `profile` may be null. Empty fields are omitted rather than replaced by
    // placeholders. Oversize fields are bounded with an explicit truncation
    // marker so content is never silently dropped.
    static std::string build(const AiProfile* profile);
};

} // namespace answered
