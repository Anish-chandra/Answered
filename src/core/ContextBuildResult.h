#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace answered {

// ============================================================================
// ContextBuildResult — result of context assembly via ContextBuilder.
// ============================================================================

struct ContextBuildResult
{
    // Final assembled provider-bound content.
    // This is the exact text that will be passed to the AI engine
    // as request.userContext or integrated into the request body.
    std::string assembled;

    // Exact character count of the assembled content.
    size_t characterCount{0};

    // Heuristic estimated token count (characterCount / 4).
    // Not an exact tokenizer count; per-provider limits may vary.
    size_t estimatedTokenCount{0};

    // Configured input budget (from ContextBudget).
    size_t inputBudget{0};

    // Output token reserve (from ContextBudget).
    size_t outputReserve{0};

    // Sources that were included in the assembled content, in priority order.
    // Used for logging and diagnostics.
    std::vector<std::string> includedSources;

    // Sources that were excluded (budget exhausted or disabled), with reason.
    std::vector<std::string> excludedSources;

    // Human-readable truncation explanation.
    std::string truncationInfo;

    // Any validation errors encountered during assembly.
    std::string validationErrors;

    // Default-constructed result: empty, all zeros, no sources.
    ContextBuildResult() = default;
};

} // namespace answered