#pragma once

// Pure routing rules for the Audio tab, shared by AudioSession and the tests.

#include <string>

#include "interview/InterviewTypes.h"
#include "interview/QuestionDetector.h"

namespace answered::audio::routing {

// The interviewer role owns the AI question path. In two-source mode only the
// loopback stream is the interviewer; in single-source mode the user's chosen
// role decides.
inline bool isInterviewerRole(bool twoSourceMode, bool singleSourceIsInterviewer,
                              interview::Speaker speaker)
{
    if (speaker == interview::Speaker::Interviewer) {
        return true;
    }
    return !twoSourceMode && singleSourceIsInterviewer;
}

// Returns true when a final utterance should create an AI request:
// interviewer role, a detectable question, and not the same question twice.
inline bool shouldSubmitQuestion(bool interviewerRole, const std::string& text,
                                 const std::string& lastSubmittedNormalized,
                                 std::string* questionOut)
{
    if (!interviewerRole) {
        return false;
    }
    const std::string segment = interview::QuestionDetector::lastQuestionSegment(text);
    if (segment.empty()) {
        return false;
    }
    const std::string normalized = interview::QuestionDetector::normalize(segment);
    if (!lastSubmittedNormalized.empty() && normalized == lastSubmittedNormalized) {
        return false;
    }
    if (questionOut != nullptr) {
        *questionOut = segment;
    }
    return true;
}

} // namespace answered::audio::routing
