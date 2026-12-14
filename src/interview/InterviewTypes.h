#pragma once

#include <cstdint>
#include <string>

namespace answered::interview {

// Who produced a piece of transcript.
enum class Speaker
{
    Interviewer, // system-audio loopback
    You,         // microphone
    System       // status/notice text
};

inline const char* speakerName(Speaker speaker)
{
    switch (speaker) {
    case Speaker::Interviewer: return "Interviewer";
    case Speaker::You:         return "You";
    case Speaker::System:      return "System";
    }
    return "System";
}

inline const char* speakerPrefix(Speaker speaker)
{
    switch (speaker) {
    case Speaker::Interviewer: return "[Interviewer]";
    case Speaker::You:         return "[You]";
    case Speaker::System:      return "[System]";
    }
    return "[System]";
}

// One line of the live transcript. Partials are replaced by the final text of
// the same speaker; only finalized entries are persisted.
struct TranscriptEntry
{
    uint64_t timestampMs{0};
    Speaker speaker{Speaker::System};
    std::string text;
    bool isFinal{false};
    bool isQuestion{false};
};

// Output of a speech-to-text provider.
struct TranscriptChunk
{
    Speaker speaker{Speaker::System};
    std::string text;
    bool isFinal{false};
};

inline std::string speakerLabel(Speaker speaker)
{
    return speakerName(speaker);
}

} // namespace answered::interview
