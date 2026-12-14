#include "interview/TranscriptManager.h"

#include <algorithm>

namespace answered::interview {

namespace {

std::string joinRecent(const std::vector<TranscriptEntry>& entries,
                       size_t maxChars, bool onlyOneSpeaker,
                       Speaker speaker)
{
    std::string result;
    // Walk backwards so the newest lines win when the cap is reached.
    for (size_t i = entries.size(); i > 0; --i) {
        const TranscriptEntry& entry = entries[i - 1];
        if (entry.speaker == Speaker::System || entry.text.empty()) {
            continue;
        }
        if (onlyOneSpeaker && entry.speaker != speaker) {
            continue;
        }
        std::string line = speakerPrefix(entry.speaker);
        line += ' ';
        line += entry.text;
        if (result.empty()) {
            result = line;
        } else if (result.size() + line.size() + 1 <= maxChars) {
            result = line + "\n" + result;
        } else {
            break;
        }
        if (result.size() >= maxChars) {
            break;
        }
    }
    if (result.size() > maxChars) {
        result.resize(maxChars);
    }
    return result;
}

} // namespace

TranscriptManager::TranscriptManager(size_t maxEntries)
    : m_maxEntries(std::max<size_t>(1, maxEntries))
{
}

size_t TranscriptManager::addChunk(const TranscriptChunk& chunk, uint64_t nowMs)
{
    const std::string text = chunk.text;
    if (text.empty()) {
        return static_cast<size_t>(-1);
    }

    if (!chunk.isFinal) {
        // Replace an existing trailing partial of the same speaker.
        for (size_t i = m_entries.size(); i > 0; --i) {
            TranscriptEntry& entry = m_entries[i - 1];
            if (entry.speaker == chunk.speaker && !entry.isFinal) {
                entry.text = text;
                entry.timestampMs = nowMs;
                return i - 1;
            }
            if (entry.speaker == chunk.speaker && entry.isFinal) {
                break;
            }
        }
        m_entries.push_back(TranscriptEntry{ nowMs, chunk.speaker, text, false, false });
        trimOverflow();
        return m_entries.size() - 1;
    }

    // Final: drop any partial of this speaker, then append.
    for (size_t i = m_entries.size(); i > 0; --i) {
        if (m_entries[i - 1].speaker == chunk.speaker && !m_entries[i - 1].isFinal) {
            m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(i - 1));
            break;
        }
    }
    m_entries.push_back(TranscriptEntry{ nowMs, chunk.speaker, text, true, false });
    trimOverflow();
    return m_entries.size() - 1;
}

void TranscriptManager::markQuestion(size_t index, bool isQuestion)
{
    if (index < m_entries.size()) {
        m_entries[index].isQuestion = isQuestion;
    }
}

bool TranscriptManager::markLastQuestion(bool isQuestion)
{
    for (size_t i = m_entries.size(); i > 0; --i) {
        TranscriptEntry& entry = m_entries[i - 1];
        if (entry.speaker == Speaker::Interviewer && entry.isFinal) {
            entry.isQuestion = isQuestion;
            return true;
        }
    }
    return false;
}

void TranscriptManager::clear()
{
    m_entries.clear();
}

void TranscriptManager::trimOverflow()
{
    if (m_entries.size() > m_maxEntries) {
        const size_t excess = m_entries.size() - m_maxEntries;
        m_entries.erase(m_entries.begin(),
                        m_entries.begin() + static_cast<std::ptrdiff_t>(excess));
    }
}

std::string TranscriptManager::recentText(size_t maxChars) const
{
    return joinRecent(m_entries, maxChars, false, Speaker::System);
}

std::string TranscriptManager::recentTextForSpeaker(Speaker speaker, size_t maxChars) const
{
    return joinRecent(m_entries, maxChars, true, speaker);
}

std::string TranscriptManager::fullText() const
{
    std::string result;
    for (const TranscriptEntry& entry : m_entries) {
        result += speakerPrefix(entry.speaker);
        result += ' ';
        result += entry.text;
        if (!entry.isFinal) {
            result += " (partial)";
        }
        result += '\n';
    }
    return result;
}

} // namespace answered::interview
