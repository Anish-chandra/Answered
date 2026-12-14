#pragma once

#include <cstddef>

namespace answered {

// ============================================================================
// ContextBudget — configurable context budget engine.
// ============================================================================

struct ContextBudget
{
    // Maximum estimated input tokens allowed in the assembled request.
    // Configurable per-provider/model when limits are known.
    size_t maxInputTokens{8192};

    // Maximum output tokens to reserve for the model's response.
    // When set, reduces the available input budget.
    size_t maxOutputTokens{4096};

    // Whether an output reserve is active.
    bool hasReserve{true};

    // Number of output tokens reserved. Only used when hasReserve is true.
    size_t reservedOutputTokens{0};

    // Construct with defaults suitable for a typical request.
    ContextBudget() = default;

    // Construct with explicit values.
    ContextBudget(size_t maxInput, size_t maxOutput, bool hasReserve = true,
                   size_t reservedOutput = 0)
        : maxInputTokens(maxInput)
        , maxOutputTokens(maxOutput)
        , hasReserve(hasReserve)
        , reservedOutputTokens(reservedOutput)
    {}

    // Available input tokens after reserving output capacity.
    size_t availableInput() const
    {
        if (hasReserve && reservedOutputTokens > 0) {
            return maxInputTokens - reservedOutputTokens;
        }
        return maxInputTokens;
    }

    // Total input budget (before output reserve subtraction).
    size_t inputBudget() const { return maxInputTokens; }

    // Output reserve size.
    size_t outputReserve() const {
        return hasReserve ? reservedOutputTokens : 0;
    }

    // Adjustment helpers.
    void setMaxInput(size_t tokens) { maxInputTokens = tokens; }
    void setMaxOutput(size_t tokens) { maxOutputTokens = tokens; }
    void setReserve(bool enable, size_t reserved = 0)
    {
        hasReserve = enable;
        reservedOutputTokens = (enable && reserved > 0) ? reserved : 0;
    }

    // Heuristic estimate: approximately 4 characters per token.
    // Not an exact tokenizer count; per-provider limits may vary.
    static size_t estimateTokens(size_t characterCount)
    {
        return characterCount / 4;
    }

    static size_t estimatedCharacterCount(size_t tokenCount)
    {
        return tokenCount * 4;
    }
};

// ============================================================================
// ContextLayer — identifies the five distinct context sources.
// ============================================================================

enum class ContextLayer
{
    // Layer 1: Mandatory provider / system instructions.
    // Always included, never truncated, never removed.
    SystemInstructions,

    // Layer 2: User personalization (resume, skills, project background,
    // custom instructions). Configurable enable/disable per request.
    Personalization,

    // Layer 3: User-selected attachment context.
    // DOC_START / DOC_END delimited extracted text from attached files.
    Attachments,

    // Layer 4: Rolling conversation summary.
    // One summary per conversation; original messages preserved unchanged.
    Summary,

    // Layer 5: Recent conversation history and current prompt.
    // Most recent turns; current prompt always included.
    RecentHistory
};

} // namespace answered