#pragma once

#include <cstdint>
#include <string>

namespace answered::interview {

struct QuestionDetectorConfig
{
    // How long a candidate must stay unchanged before it is considered final.
    int silenceMs{1800};
    // Minimum normalized length to avoid firing on fragments.
    size_t minLength{8};
};

// Lightweight interview-question detector.
//
// Works on partial and final interviewer text:
// - a candidate is only emitted once it has been stable for silenceMs,
// - the same normalized question is never emitted twice,
// - question marks and common technical/behavioral interview phrases count.
class QuestionDetector
{
public:
    explicit QuestionDetector(QuestionDetectorConfig config = {});

    // Feeds the latest interviewer text. Returns true when a new question was
    // finalized; `questionOut` receives the raw sentence.
    bool observe(const std::string& text, uint64_t nowMs, std::string* questionOut);

    void reset();

    // Pure predicates (testable).
    static bool looksLikeQuestion(const std::string& text);
    static std::string normalize(const std::string& text);
    static std::string lastQuestionSegment(const std::string& text);

    const QuestionDetectorConfig& config() const { return m_config; }
    void setConfig(const QuestionDetectorConfig& config) { m_config = config; }

private:
    QuestionDetectorConfig m_config;
    std::string m_candidate;       // normalized last seen candidate
    std::string m_lastEmitted;      // normalized last emitted question
    uint64_t m_candidateSinceMs{0};
    bool m_hasCandidate{false};
};

} // namespace answered::interview
