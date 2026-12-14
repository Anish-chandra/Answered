#include "interview/InterviewContext.h"

#include <algorithm>

namespace answered::interview {

namespace {

std::string trim(const std::string& value)
{
    const size_t begin = value.find_first_not_of(" \t\r\n");
    if (begin == std::string::npos) {
        return {};
    }
    const size_t end = value.find_last_not_of(" \t\r\n");
    return value.substr(begin, end - begin + 1);
}

// Trims to `limit` bytes without cutting a UTF-8 sequence in half.
std::string boundText(const std::string& value, size_t limit)
{
    if (value.size() <= limit) {
        return value;
    }
    size_t cut = limit;
    while (cut > 0 && (static_cast<unsigned char>(value[cut]) & 0xC0) == 0x80) {
        --cut;
    }
    return value.substr(0, cut);
}

void appendField(std::string& out, const char* label, const std::string& value,
                 size_t perField, size_t& remaining)
{
    if (value.empty() || remaining == 0) {
        return;
    }
    const std::string bounded = boundText(value, std::min(perField, remaining));
    if (bounded.empty()) {
        return;
    }
    out += label;
    out += ":\n";
    out += bounded;
    out += "\n\n";
    remaining -= std::min(remaining, bounded.size());
}

} // namespace

bool InterviewProfile::empty() const
{
    return resume.empty() && jobDescription.empty() && targetRole.empty() &&
        company.empty() && techStack.empty() && projects.empty() && notes.empty();
}

size_t InterviewProfile::totalChars() const
{
    return resume.size() + jobDescription.size() + targetRole.size() +
        company.size() + techStack.size() + projects.size() + notes.size();
}

void clampInterviewProfile(InterviewProfile* profile,
                           const InterviewContextLimits& limits)
{
    if (profile == nullptr) {
        return;
    }
    profile->resume = boundText(trim(profile->resume), limits.maxFieldChars);
    profile->jobDescription = boundText(trim(profile->jobDescription), limits.maxFieldChars);
    profile->targetRole = boundText(trim(profile->targetRole), limits.maxFieldChars);
    profile->company = boundText(trim(profile->company), limits.maxFieldChars);
    profile->techStack = boundText(trim(profile->techStack), limits.maxFieldChars);
    profile->projects = boundText(trim(profile->projects), limits.maxFieldChars);
    profile->notes = boundText(trim(profile->notes), limits.maxFieldChars);

    // Enforce the aggregate cap by dropping from the least critical field up.
    size_t total = profile->totalChars();
    const auto trimField = [&total, &limits](std::string& field, size_t reserved) {
        if (total + reserved <= limits.maxProfileChars || field.empty()) {
            return;
        }
        const size_t allowed = limits.maxProfileChars > total - field.size() + reserved
            ? limits.maxProfileChars - (total - field.size()) - reserved
            : 0;
        const std::string bounded = boundText(field, allowed);
        total -= field.size() - bounded.size();
        field = bounded;
    };
    trimField(profile->notes, 0);
    trimField(profile->projects, 0);
    trimField(profile->techStack, 0);
    trimField(profile->jobDescription, 0);
    trimField(profile->resume, 0);
    trimField(profile->company, 0);
    trimField(profile->targetRole, 0);
}

std::string buildProfileContext(const InterviewProfile& profile,
                                const InterviewContextLimits& limits)
{
    std::string out;
    size_t remaining = limits.maxProfileChars;
    appendField(out, "Target role", profile.targetRole, limits.maxFieldChars, remaining);
    appendField(out, "Company", profile.company, limits.maxFieldChars, remaining);
    appendField(out, "Tech stack", profile.techStack, limits.maxFieldChars, remaining);
    appendField(out, "Resume", profile.resume, limits.maxFieldChars, remaining);
    appendField(out, "Projects and experience", profile.projects, limits.maxFieldChars, remaining);
    appendField(out, "Job description", profile.jobDescription, limits.maxFieldChars, remaining);
    appendField(out, "Additional notes", profile.notes, limits.maxFieldChars, remaining);
    return out;
}

size_t estimateTokens(const std::string& text)
{
    return (text.size() + 3) / 4;
}

std::string buildAnswerPrompt(const InterviewProfile& profile,
                              const std::string& question,
                              const std::string& recentTranscript,
                              const InterviewContextLimits& limits)
{
    std::string prompt;
    prompt +=
        "You are a concise interview coach. The interviewer just asked a question. "
        "Produce an answer the candidate can scan in a few seconds.\n\n"
        "Use exactly this structure with these headings:\n"
        "1. Direct Answer / TL;DR: one or two sentences.\n"
        "2. Key Points: three or four bullets with technical details or STAR steps.\n"
        "3. Follow-up / Edge Case: one additional insight.\n\n"
        "Rules:\n"
        "- Do not invent experience, projects, metrics or achievements. Only use "
        "the candidate context below.\n"
        "- If the context is missing something, say so explicitly and suggest how "
        "the candidate can fill it in.\n"
        "- Keep the whole answer under 220 words.\n\n";

    const std::string profileContext = buildProfileContext(profile, limits);
    if (!profileContext.empty()) {
        prompt += "CANDIDATE CONTEXT (authoritative, may be incomplete):\n";
        prompt += profileContext;
    }
    if (!recentTranscript.empty()) {
        prompt += "RECENT TRANSCRIPT (bounded):\n";
        prompt += boundText(recentTranscript, limits.maxRecentTranscriptChars);
        prompt += "\n\n";
    }
    prompt += "INTERVIEWER QUESTION:\n";
    prompt += trim(question);
    prompt += "\n";
    return prompt;
}

std::string buildPracticeQuestionPrompt(const InterviewProfile& profile,
                                        bool behavioral, int difficulty,
                                        const std::string& previousQuestion,
                                        const InterviewContextLimits& limits)
{
    std::string prompt;
    prompt += "You are conducting a mock interview. Ask exactly one next question.\n";
    prompt += behavioral
        ? "Type: behavioral (STAR-style, teamwork, conflict, leadership, failure).\n"
        : "Type: technical (system design, coding, debugging, complexity).\n";
    prompt += "Difficulty: ";
    prompt += difficulty <= 0 ? "easy" : difficulty == 1 ? "medium" : "hard";
    prompt += ".\n";
    prompt += "Do not answer the question yourself. Do not add commentary. "
              "Output only the question.\n";
    if (!previousQuestion.empty()) {
        prompt += "Do not repeat this previous question: ";
        prompt += boundText(previousQuestion, 400);
        prompt += "\n";
    }
    const std::string profileContext = buildProfileContext(profile, limits);
    if (!profileContext.empty()) {
        prompt += "CANDIDATE CONTEXT:\n";
        prompt += profileContext;
    }
    return prompt;
}

std::string buildEvaluationPrompt(const InterviewProfile& profile,
                                  const std::string& question,
                                  const std::string& answer,
                                  const InterviewContextLimits& limits)
{
    std::string prompt;
    prompt +=
        "Evaluate the candidate's answer to the interview question.\n"
        "Structure:\n"
        "1. Score (1-5) with one-line justification.\n"
        "2. Technical correctness.\n"
        "3. Clarity and completeness.\n"
        "4. Suggested improvements.\n"
        "5. Strengths to keep.\n\n"
        "Do not invent facts about the candidate. Be specific and brief.\n\n";
    const std::string profileContext = buildProfileContext(profile, limits);
    if (!profileContext.empty()) {
        prompt += "CANDIDATE CONTEXT:\n";
        prompt += profileContext;
    }
    prompt += "QUESTION:\n" + trim(question) + "\n\n";
    prompt += "CANDIDATE ANSWER:\n" + boundText(answer, limits.maxFieldChars) + "\n";
    return prompt;
}

} // namespace answered::interview
