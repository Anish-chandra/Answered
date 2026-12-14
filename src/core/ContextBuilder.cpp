#include "pch.h"
#include "core/ContextBuilder.h"
#include "core/ContextBudget.h"
#include "core/ContextBuildResult.h"

#include <algorithm>
#include <cctype>
#include <string>

namespace answered {

namespace {

// Truncates UTF-8 text to at most maxBytes bytes without splitting a
// multi-byte sequence. The limit counts bytes; the cut is moved back to the
// start of the character that would be split.
std::string truncateUtf8(const std::string& text, size_t maxBytes)
{
    if (text.size() <= maxBytes) {
        return text;
    }
    size_t cut = maxBytes;
    // Move back while the next byte is a continuation byte (10xxxxxx).
    while (cut > 0 &&
           (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) {
        --cut;
    }
    return text.substr(0, cut);
}

// Truncates with a trailing "..." notice when content is cut. The notice is
// included inside maxBytes.
std::string truncateWithNotice(const std::string& text, size_t maxBytes)
{
    if (text.size() <= maxBytes) {
        return text;
    }
    if (maxBytes <= 3) {
        return truncateUtf8(text, maxBytes);
    }
    std::string result = truncateUtf8(text, maxBytes - 3);
    result += "...";
    return result;
}

std::string sizeText(size_t value)
{
    return std::to_string(value);
}

} // namespace

// ============================================================================
// ContextBuilder::plan
// ============================================================================

ContextPlan ContextBuilder::plan(
    const std::string& systemInstructions,
    const std::string& userMessage,
    const std::string& attachmentContext,
    const std::string& personalization,
    size_t conversationHistoryChars,
    const std::string& conversationSummary,
    const ContextBudget& budget)
{
    ContextPlan plan;

    plan.inputBudget = budget.inputBudget();
    plan.outputReserve = budget.outputReserve();
    plan.historyChars = conversationHistoryChars;

    // Available input budget after the output reserve. Guarded against
    // underflow when the reserve exceeds the configured input budget.
    const size_t available = plan.inputBudget > plan.outputReserve
        ? plan.inputBudget - plan.outputReserve
        : 0;

    ContextBuildResult& result = plan.result;
    result.inputBudget = plan.inputBudget;
    result.outputReserve = plan.outputReserve;

    // --- Mandatory layers -------------------------------------------------
    // 1. System instructions: never removed, never truncated.
    plan.systemInstructions = systemInstructions;
    result.includedSources.push_back("system_instructions");
    size_t used = plan.systemInstructions.size();
    if (plan.systemInstructions.size() > available) {
        result.validationErrors +=
            "System instructions exceed the input budget (" +
            sizeText(plan.systemInstructions.size()) + " bytes > " +
            sizeText(available) + " available); ";
    }

    // 2. Current user prompt: never removed, never truncated.
    plan.userPrompt = userMessage;
    result.includedSources.push_back("user_prompt");
    used += plan.userPrompt.size();
    if (used > available) {
        plan.promptExceedsBudget = true;
        result.validationErrors +=
            "The current prompt does not fit the input budget together with the "
            "mandatory instructions; it is preserved in full (" +
            sizeText(used) + " bytes > " + sizeText(available) + " available); ";
    }

    size_t remaining = available > used ? available - used : 0;

    // --- Optional layers, in priority order --------------------------------
    // 3. Personalization.
    if (!personalization.empty()) {
        const size_t chars = personalization.size();
        if (chars <= remaining) {
            plan.personalization = personalization;
            plan.personalizationIncluded = true;
            remaining -= chars;
        } else if (remaining > 8) {
            plan.personalization = truncateWithNotice(personalization, remaining);
            plan.personalizationIncluded = true;
            plan.personalizationTruncated = true;
            remaining -= plan.personalization.size();
            result.excludedSources.push_back(
                "personalization (truncated: " + sizeText(chars) + " bytes)");
        } else {
            result.excludedSources.push_back(
                "personalization (omitted: budget exhausted)");
        }
    }

    // 4. Attachments.
    if (!attachmentContext.empty()) {
        const size_t chars = attachmentContext.size();
        if (chars <= remaining) {
            plan.attachments = attachmentContext;
            plan.attachmentsIncluded = true;
            remaining -= chars;
        } else if (remaining > 8) {
            plan.attachments = truncateWithNotice(attachmentContext, remaining);
            plan.attachmentsIncluded = true;
            plan.attachmentsTruncated = true;
            remaining -= plan.attachments.size();
            result.excludedSources.push_back(
                "attachments (truncated: " + sizeText(chars) + " bytes)");
        } else {
            result.excludedSources.push_back(
                "attachments (omitted: budget exhausted)");
        }
    }

    // 5. Conversation summary.
    if (!conversationSummary.empty()) {
        const size_t chars = conversationSummary.size();
        if (chars <= remaining) {
            plan.summary = conversationSummary;
            plan.summaryIncluded = true;
            remaining -= chars;
        } else if (remaining > 8) {
            plan.summary = truncateWithNotice(conversationSummary, remaining);
            plan.summaryIncluded = true;
            plan.summaryTruncated = true;
            remaining -= plan.summary.size();
            result.excludedSources.push_back(
                "summary (truncated: " + sizeText(chars) + " bytes)");
        } else {
            result.excludedSources.push_back(
                "summary (omitted: budget exhausted)");
        }
    }

    // 6. Recent-history marker (informational; history messages themselves
    //    are carried in the request's message array).
    std::string historyMarker;
    if (conversationHistoryChars > 0) {
        historyMarker = "\nRECENT_HISTORY_START[" +
            sizeText(conversationHistoryChars) + "chars]RECENT_HISTORY_END";
        if (historyMarker.size() <= remaining) {
            remaining -= historyMarker.size();
        } else {
            plan.historyOmitted = true;
            historyMarker.clear();
            result.excludedSources.push_back(
                "recent_history (omitted: budget exhausted)");
        }
    }

    // --- Assemble the diagnostic view --------------------------------------
    std::string& assembled = result.assembled;
    assembled = plan.systemInstructions;
    assembled += "\nUSER_PROMPT_START\n" + plan.userPrompt + "\nUSER_PROMPT_END";
    if (plan.personalizationIncluded) {
        result.includedSources.push_back("personalization");
        assembled += "\nPERSONALIZATION_START\n" + plan.personalization +
                     "\nPERSONALIZATION_END";
    }
    if (plan.attachmentsIncluded) {
        result.includedSources.push_back("attachments");
        assembled += "\nDOC_START\n" + plan.attachments + "\nDOC_END";
    }
    if (plan.summaryIncluded) {
        result.includedSources.push_back("summary");
        assembled += "\nSUMMARY_START\n" + plan.summary + "\nSUMMARY_END";
    }
    if (!historyMarker.empty()) {
        result.includedSources.push_back("recent_history");
        assembled += historyMarker;
    }

    plan.usedChars = plan.systemInstructions.size() + plan.userPrompt.size() +
        (plan.personalizationIncluded ? plan.personalization.size() : 0) +
        (plan.attachmentsIncluded ? plan.attachments.size() : 0) +
        (plan.summaryIncluded ? plan.summary.size() : 0) +
        historyMarker.size();

    result.characterCount = plan.usedChars;
    result.estimatedTokenCount = ContextBudget::estimateTokens(result.characterCount);

    if (!result.validationErrors.empty() || !result.excludedSources.empty()) {
        std::string reasons;
        for (const auto& source : result.excludedSources) {
            if (!reasons.empty()) {
                reasons += "; ";
            }
            reasons += source;
        }
        result.truncationInfo = result.validationErrors + reasons;
    } else {
        result.truncationInfo =
            "No truncation applied; all included layers fit within budget.";
    }

    return plan;
}

// ============================================================================
// ContextBuilder::build (5-layer form)
// ============================================================================

ContextBuildResult ContextBuilder::build(
    const std::string& systemInstructions,
    const std::string& userMessage,
    const std::string& attachmentContext,
    size_t conversationHistoryChars,
    const ContextBudget& budget)
{
    return plan(systemInstructions, userMessage, attachmentContext, {},
                conversationHistoryChars, {}, budget).result;
}

// ============================================================================
// ContextBuilder::build (extended form with personalization and summary)
// ============================================================================

ContextBuildResult ContextBuilder::build(
    const std::string& systemInstructions,
    const std::string& userMessage,
    const std::string& attachmentContext,
    const std::string& personalization,
    size_t conversationHistoryChars,
    const std::string& conversationSummary,
    const ContextBudget& budget)
{
    return plan(systemInstructions, userMessage, attachmentContext,
                personalization, conversationHistoryChars,
                conversationSummary, budget).result;
}

} // namespace answered
