#include "core/ConversationExporter.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>

#include "core/Utf8.h"

namespace answered {

namespace {

constexpr size_t kMaxFilenameStemBytes = 80;

// Collapses every whitespace run (including newlines) into one space and
// trims the result. Used for text that must stay on a single Markdown line.
std::string singleLine(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    bool lastWasSpace = true; // also trims leading whitespace
    for (char c : text) {
        unsigned char uc = static_cast<unsigned char>(c);
        if (uc < 32 || c == ' ') {
            if (!lastWasSpace) {
                out.push_back(' ');
                lastWasSpace = true;
            }
            continue;
        }
        out.push_back(c);
        lastWasSpace = false;
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

// Normalizes CRLF / lone CR to LF for a stable Markdown document.
std::string normalizeNewlines(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                continue;
            }
            out.push_back('\n');
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string formatTimestamp(uint64_t millisecondsSinceEpoch)
{
    if (millisecondsSinceEpoch == 0) {
        return "unknown";
    }
    const std::time_t seconds =
        static_cast<std::time_t>(millisecondsSinceEpoch / 1000);
    std::tm tm{};
    if (gmtime_s(&tm, &seconds) != 0) {
        return "unknown";
    }
    char buffer[32]{};
    if (std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S UTC", &tm) == 0) {
        return "unknown";
    }
    return buffer;
}

const char* roleLabel(ai::Role role)
{
    switch (role) {
    case ai::Role::User:      return "User";
    case ai::Role::Assistant: return "Assistant";
    case ai::Role::System:    return "System";
    }
    return "Message";
}

// Ids are rendered in a code span; backticks would break it.
std::string codeSpanText(const std::string& text)
{
    std::string out = singleLine(text);
    for (char& c : out) {
        if (c == '`') {
            c = '\'';
        }
    }
    return out;
}

bool isReservedDeviceName(const std::string& stem)
{
    static const char* const kReserved[] = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    };
    std::string base = stem;
    const size_t dot = base.find('.');
    if (dot != std::string::npos) {
        base = base.substr(0, dot);
    }
    std::transform(base.begin(), base.end(), base.begin(),
        [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    for (const char* reserved : kReserved) {
        if (base == reserved) {
            return true;
        }
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------
// Markdown rendering
// ---------------------------------------------------------------------------

std::string ConversationExporter::toMarkdown(const ai::Conversation& conversation,
                                             const std::string& profileName)
{
    std::string markdown;
    // Rough estimate: header plus a label per message.
    markdown.reserve(320 + conversation.messages.size() * 48);

    const std::string title = singleLine(conversation.title);
    markdown += "# ";
    markdown += title.empty() ? "Untitled conversation" : title;
    markdown += "\n\n";

    markdown += "- **Conversation ID:** `";
    markdown += codeSpanText(conversation.id.empty() ? "unknown" : conversation.id);
    markdown += "`\n";
    markdown += "- **Created:** " + formatTimestamp(conversation.createdAt) + "\n";
    markdown += "- **Last updated:** " + formatTimestamp(conversation.updatedAt) + "\n";

    const std::string profile =
        !profileName.empty() ? profileName : conversation.profileId;
    markdown += "- **Profile:** ";
    markdown += profile.empty() ? "none" : singleLine(profile);
    markdown += "\n";
    markdown += "- **Provider:** ";
    markdown += conversation.providerId.empty() ? "not set"
                                               : singleLine(conversation.providerId);
    markdown += "\n";
    markdown += "- **Model:** ";
    markdown += conversation.modelId.empty() ? "not set"
                                            : singleLine(conversation.modelId);
    markdown += "\n\n";

    if (conversation.messages.empty()) {
        markdown += "---\n\n*This conversation has no messages.*\n";
        return markdown;
    }

    markdown += "---\n";
    for (const ai::ChatMessage& message : conversation.messages) {
        markdown += "\n## ";
        markdown += roleLabel(message.role);
        markdown += "\n\n";

        const std::string content = normalizeNewlines(message.content);
        if (content.empty()) {
            markdown += "*(empty message)*\n";
            continue;
        }
        markdown += content;
        if (markdown.back() != '\n') {
            markdown += '\n';
        }
    }

    markdown += "\n---\n\n*End of conversation.*\n";
    return markdown;
}

// ---------------------------------------------------------------------------
// File writing
// ---------------------------------------------------------------------------

bool ConversationExporter::writeMarkdownFile(const std::string& markdown,
                                             const std::string& path,
                                             std::string* error)
{
    const auto fail = [error](const std::string& message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };

    if (path.empty()) {
        return fail("The destination path is empty.");
    }
    const std::wstring widePath = answered::from_utf8(path);
    if (widePath.empty()) {
        return fail("The destination path is not valid UTF-8.");
    }

    std::error_code ec;
    const std::filesystem::path fsPath(widePath);
    if (std::filesystem::is_directory(fsPath, ec)) {
        return fail("The destination is a directory: " + path);
    }

    std::ofstream file(fsPath, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) {
        return fail("Could not open the file for writing: " + path);
    }
    file.write(markdown.data(), static_cast<std::streamsize>(markdown.size()));
    file.flush();
    if (!file) {
        file.close();
        return fail("Could not write the file: " + path);
    }
    file.close();
    if (file.fail()) {
        return fail("Could not close the file after writing: " + path);
    }

    if (error != nullptr) {
        error->clear();
    }
    return true;
}

bool ConversationExporter::exportConversation(const ai::Conversation& conversation,
                                              const std::string& path,
                                              const std::string& profileName,
                                              std::string* error)
{
    return writeMarkdownFile(toMarkdown(conversation, profileName), path, error);
}

// ---------------------------------------------------------------------------
// Filename sanitization
// ---------------------------------------------------------------------------

std::string ConversationExporter::safeFilenameStem(const std::string& title)
{
    std::string stem = singleLine(title);

    // Characters that are invalid in Windows file names (plus control chars).
    const std::string invalid = "<>:\"/\\|?*";
    for (char& c : stem) {
        if (static_cast<unsigned char>(c) < 32 ||
            invalid.find(c) != std::string::npos) {
            c = '_';
        }
    }

    // Windows strips trailing dots and spaces from file names.
    while (!stem.empty() && (stem.back() == '.' || stem.back() == ' ')) {
        stem.pop_back();
    }

    // Bound the length without splitting a UTF-8 sequence.
    if (stem.size() > kMaxFilenameStemBytes) {
        size_t cut = kMaxFilenameStemBytes;
        while (cut > 0 && (static_cast<unsigned char>(stem[cut]) & 0xC0) == 0x80) {
            --cut;
        }
        stem.resize(cut);
        while (!stem.empty() && (stem.back() == '.' || stem.back() == ' ')) {
            stem.pop_back();
        }
    }

    if (stem.empty()) {
        stem = "conversation";
    }
    // Reserved device names are invalid even with an extension.
    if (isReservedDeviceName(stem)) {
        stem = "_" + stem;
    }
    return stem;
}

} // namespace answered
