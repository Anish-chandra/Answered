#include "interview/QuestionDetector.h"

#include <algorithm>
#include <cctype>
#include <vector>

namespace answered::interview {

namespace {

std::string toLowerAscii(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

std::string trim(const std::string& value)
{
    const size_t begin = value.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return {};
    }
    const size_t end = value.find_last_not_of(" \t\r\n");
    return value.substr(begin, end - begin + 1);
}

const char* const kQuestionPrefixes[] = {
    "can you", "could you", "would you", "will you", "do you", "did you",
    "have you", "are you", "is there", "was there", "what", "why", "how",
    "when", "where", "which", "who", "whose", "tell me", "describe",
    "explain", "walk me through", "talk about", "give me", "share",
    "let's say", "suppose", "imagine", "what's", "how's", "why's"
};

const char* const kTechnicalPatterns[] = {
    "time complexity", "space complexity", "big o", "design a", "design an",
    "how would you", "implement", "difference between", "trade-off",
    "tradeoff", "edge case", "race condition", "deadlock", "memory leak",
    "unit test", "scalability", "database", "api", "algorithm", "data structure",
    "complexity of", "optimize", "debug"
};

const char* const kBehavioralPatterns[] = {
    "tell me about", "describe a time", "give an example", "challenge",
    "conflict", "teamwork", "leadership", "failure", "proud of", "why should we",
    "why do you want", "strength", "weakness", "handle pressure", "deadline",
    "disagree", "mentor", "learn from"
};

bool containsAny(const std::string& text, const char* const* patterns, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (text.find(patterns[i]) != std::string::npos) {
            return true;
        }
    }
    return false;
}

} // namespace

QuestionDetector::QuestionDetector(QuestionDetectorConfig config)
    : m_config(config)
{
}

std::string QuestionDetector::normalize(const std::string& text)
{
    std::string result;
    result.reserve(text.size());
    bool lastWasSpace = true;
    for (unsigned char ch : text) {
        if (std::isspace(ch) != 0) {
            if (!lastWasSpace) {
                result.push_back(' ');
                lastWasSpace = true;
            }
        } else {
            result.push_back(static_cast<char>(std::tolower(ch)));
            lastWasSpace = false;
        }
    }
    return trim(result);
}

bool QuestionDetector::looksLikeQuestion(const std::string& text)
{
    const std::string trimmed = trim(text);
    if (trimmed.size() < 4) {
        return false;
    }
    const std::string lower = toLowerAscii(trimmed);

    if (lower.find('?') != std::string::npos) {
        return true;
    }
    for (const char* prefix : kQuestionPrefixes) {
        if (lower.rfind(prefix, 0) == 0) {
            return true;
        }
    }
    if (containsAny(lower, kTechnicalPatterns,
                    sizeof(kTechnicalPatterns) / sizeof(kTechnicalPatterns[0]))) {
        return true;
    }
    return containsAny(lower, kBehavioralPatterns,
                       sizeof(kBehavioralPatterns) / sizeof(kBehavioralPatterns[0]));
}

std::string QuestionDetector::lastQuestionSegment(const std::string& text)
{
    // Split on sentence terminators and newlines, keep the last non-empty
    // segment that looks like a question.
    std::vector<std::string> segments;
    std::string current;
    for (char ch : text) {
        if (ch == '\n' || ch == '\r') {
            segments.push_back(current);
            current.clear();
        } else {
            current.push_back(ch);
            if (ch == '?' || ch == '.' || ch == '!') {
                segments.push_back(current);
                current.clear();
            }
        }
    }
    if (!current.empty()) {
        segments.push_back(current);
    }
    for (size_t i = segments.size(); i > 0; --i) {
        const std::string candidate = trim(segments[i - 1]);
        if (looksLikeQuestion(candidate)) {
            return candidate;
        }
    }
    return {};
}

bool QuestionDetector::observe(const std::string& text, uint64_t nowMs,
                               std::string* questionOut)
{
    const std::string segment = lastQuestionSegment(text);
    if (segment.empty()) {
        return false;
    }
    const std::string normalized = normalize(segment);
    if (normalized.size() < m_config.minLength) {
        return false;
    }

    if (!m_hasCandidate || normalized != m_candidate) {
        m_candidate = normalized;
        m_candidateSinceMs = nowMs;
        m_hasCandidate = true;
        return false;
    }
    if (normalized == m_lastEmitted) {
        return false; // never trigger twice on the same question
    }
    if (nowMs - m_candidateSinceMs < static_cast<uint64_t>(m_config.silenceMs)) {
        return false; // wait for the silence interval
    }

    m_lastEmitted = normalized;
    if (questionOut != nullptr) {
        *questionOut = segment;
    }
    return true;
}

void QuestionDetector::reset()
{
    m_candidate.clear();
    m_lastEmitted.clear();
    m_candidateSinceMs = 0;
    m_hasCandidate = false;
}

} // namespace answered::interview
