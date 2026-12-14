#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "core/ContextBuildResult.h"

namespace answered {

// Forward declaration (defined in core/ContextBudget.h).
struct ContextBudget;

// ============================================================================
// ContextPlan — per-layer result of budget planning.
//
// Holds exactly the content that will be placed into the outgoing request
// after deterministic priority ordering and UTF-8-safe truncation:
//   1. System instructions (mandatory, never truncated)
//   2. Current user prompt  (mandatory, never truncated)
//   3. Personalization
//   4. Attachments
//   5. Conversation summary
//   6. Recent-history marker (informational)
//
// The same plan feeds BOTH the context preview and the outgoing request, so
// the two can never drift.
// ============================================================================

struct ContextPlan
{
    std::string systemInstructions; // mandatory
    std::string userPrompt;         // mandatory

    // Budgeted optional layers: exactly the text that is sent ("" if the
    // layer was disabled, empty or omitted).
    std::string personalization;
    std::string attachments;
    std::string summary;

    bool personalizationIncluded{false};
    bool attachmentsIncluded{false};
    bool summaryIncluded{false};
    bool personalizationTruncated{false};
    bool attachmentsTruncated{false};
    bool summaryTruncated{false};
    bool historyOmitted{false};

    // True when mandatory content (system instructions + prompt) alone
    // exceeds the input budget. The prompt is preserved in full and the
    // condition is reported, never silently truncated.
    bool promptExceedsBudget{false};

    size_t historyChars{0};
    size_t inputBudget{0};
    size_t outputReserve{0};
    size_t usedChars{0};

    // Assembled diagnostic view plus included/excluded sources. The
    // assembled text is a rendering of the plan, not a second source of
    // truth.
    ContextBuildResult result;
};

// ============================================================================
// ContextBuilder — assembles the five context layers into a single
// provider-bound context respecting budget constraints.
// ============================================================================

class ContextBuilder
{
public:
    // Assembles context from the five layers in priority order,
    // respecting the configured budget.
    //
    // Returns a ContextBuildResult with assembled content, counts,
    // included/excluded sources, and truncation info.
    static ContextBuildResult build(
        const std::string& systemInstructions,
        const std::string& userMessage,
        const std::string& attachmentContext,
        size_t conversationHistoryChars,
        const ContextBudget& budget
    );

    // Extended build that accepts personalization and summary content.
    // This is the form called from AssistantUI.
    static ContextBuildResult build(
        const std::string& systemInstructions,
        const std::string& userMessage,
        const std::string& attachmentContext,
        const std::string& personalization,
        size_t conversationHistoryChars,
        const std::string& conversationSummary,
        const ContextBudget& budget
    );

    // Plans the per-layer budgeted content. Both overloads above are
    // implemented in terms of this function, and the UI uses the plan for
    // both the preview and the outgoing request.
    //
    // Token counts are heuristic estimates (approximately 4 characters per
    // token via ContextBudget::estimateTokens), not exact provider
    // tokenizer counts.
    static ContextPlan plan(
        const std::string& systemInstructions,
        const std::string& userMessage,
        const std::string& attachmentContext,
        const std::string& personalization,
        size_t conversationHistoryChars,
        const std::string& conversationSummary,
        const ContextBudget& budget
    );
};

} // namespace answered