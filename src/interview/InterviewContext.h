#pragma once

#include <cstddef>
#include <string>

namespace answered::interview {

// Interview preparation context. Resume/JD are free text pasted by the user
// (or attached through the existing attachment pipeline by the UI).
struct InterviewProfile
{
    std::string resume;
    std::string jobDescription;
    std::string targetRole;
    std::string company;
    std::string techStack;
    std::string projects;
    std::string notes;

    bool empty() const;
    size_t totalChars() const;
};

struct InterviewContextLimits
{
    size_t maxFieldChars{6000};
    size_t maxProfileChars{12000};
    // ~2000 tokens of recent transcript (4 chars/token).
    size_t maxRecentTranscriptChars{8000};
};

// Trims every field and enforces per-field and total caps without splitting
// UTF-8 code points mid-sequence (conservative byte trimming).
void clampInterviewProfile(InterviewProfile* profile,
                           const InterviewContextLimits& limits = {});

// Labelled, bounded profile block for prompts. Empty fields are omitted.
std::string buildProfileContext(const InterviewProfile& profile,
                                const InterviewContextLimits& limits = {});

// Rough token estimate (~4 characters per token), used for context budgeting.
size_t estimateTokens(const std::string& text);

// Prompt for a live answer suggestion. Enforces the required output shape
// and an explicit anti-fabrication instruction.
std::string buildAnswerPrompt(const InterviewProfile& profile,
                              const std::string& question,
                              const std::string& recentTranscript,
                              const InterviewContextLimits& limits = {});

// Prompt asking the AI to act as the interviewer.
std::string buildPracticeQuestionPrompt(const InterviewProfile& profile,
                                        bool behavioral, int difficulty,
                                        const std::string& previousQuestion,
                                        const InterviewContextLimits& limits = {});

// Prompt asking the AI to evaluate a practice answer.
std::string buildEvaluationPrompt(const InterviewProfile& profile,
                                  const std::string& question,
                                  const std::string& answer,
                                  const InterviewContextLimits& limits = {});

} // namespace answered::interview
