#pragma once

#include <string>

#include "ai/AiTypes.h"

namespace answered {

// Read-only Markdown export of a conversation.
//
// The exported document contains only conversation data: title, id,
// timestamps, profile/provider/model labels and the messages. It never
// contains API keys, credentials or application settings, and it never
// modifies the stored conversation.
class ConversationExporter
{
public:
    // Renders the conversation as Markdown (UTF-8 text, LF newlines).
    // `profileName` is optional; when empty the conversation's profile id is
    // shown instead.
    static std::string toMarkdown(const ai::Conversation& conversation,
                                  const std::string& profileName = {});

    // Writes `markdown` to `path` as UTF-8. Returns false and fills `error`
    // for an empty/invalid path, a directory destination, a permission
    // problem or any write/close failure.
    static bool writeMarkdownFile(const std::string& markdown,
                                  const std::string& path,
                                  std::string* error);

    // Convenience: render then write.
    static bool exportConversation(const ai::Conversation& conversation,
                                   const std::string& path,
                                   const std::string& profileName,
                                   std::string* error);

    // Safe filename stem (no extension) derived from a conversation title:
    // invalid Windows characters and control characters are replaced,
    // trailing dots/spaces removed, reserved device names escaped and the
    // length bounded on a UTF-8 boundary. Never empty.
    static std::string safeFilenameStem(const std::string& title);
};

} // namespace answered
