#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "interview/InterviewTypes.h"

namespace answered::interview {

// Bounded rolling transcript.
//
// Partials from one speaker replace each other instead of accumulating;
// finalized entries are kept until the entry cap is reached (oldest dropped).
// All methods run on the UI thread.
class TranscriptManager
{
public:
    explicit TranscriptManager(size_t maxEntries = 2000);

    // Applies a partial or final chunk. Returns the index of the affected
    // entry (or npos when the chunk was empty and ignored).
    size_t addChunk(const TranscriptChunk& chunk, uint64_t nowMs);

    void markQuestion(size_t index, bool isQuestion);

    // Marks the most recent finalized interviewer entry as a question.
    bool markLastQuestion(bool isQuestion = true);
    void clear();

    const std::vector<TranscriptEntry>& entries() const { return m_entries; }
    size_t size() const { return m_entries.size(); }
    bool empty() const { return m_entries.empty(); }

    // Most recent text up to maxChars, with speaker prefixes. Used for the
    // bounded AI context and question detection.
    std::string recentText(size_t maxChars) const;

    // Only finalized text of one speaker, bounded.
    std::string recentTextForSpeaker(Speaker speaker, size_t maxChars) const;

    // Complete transcript for persistence / export.
    std::string fullText() const;

private:
    void trimOverflow();

    std::vector<TranscriptEntry> m_entries;
    size_t m_maxEntries;
};

} // namespace answered::interview
