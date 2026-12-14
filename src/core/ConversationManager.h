#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/AiProfileManager.h"
#include "core/ConfigManager.h"
#include "ai/AiTypes.h"
#include "ai/ConversationTypes.h"

using answered::ai::Conversation;

namespace answered {

// Lightweight conversation list entry for the Assistant sidebar. It carries
// no message content, so listing conversations every frame stays cheap.
struct ConversationSummary
{
    std::string id;
    std::string title;
    size_t messageCount{0};
    bool isDefault{false};
    bool pinned{false};
    bool archived{false};
};

// Owns the conversation collection and the active conversation id.
// Application creates one long-lived instance; AssistantUI only reads
// snapshots and submits edits.
// All methods are thread-safe. A request takes a value snapshot of the
// active conversation before submission, so switching conversations while
// a generation is in flight cannot mutate the request that is already running.
class ConversationManager
{
public:
    // Persists the complete conversation collection plus the active id.
    // `persist` is called during initialize and after every structural change.
    using PersistFn = std::function<bool(const nlohmann::json& conversations,
                                           const std::string& activeId)>;

    ConversationManager() = default;

    // `storedConversations` is the previous JSON array (or null/missing).
    // Invalid entries are skipped and built-in defaults are restored.
    // When `persist` is provided and the stored state had to be normalized,
    // the normalized state is written back immediately.
    void initialize(const nlohmann::json& storedConversations,
                    const std::string& activeConversationId,
                    PersistFn persist);

    bool isInitialized() const;

    // Copies of the current state; safe to hold after the lock is released.
    std::vector<Conversation> conversations() const;
    std::optional<Conversation> find(const std::string& id) const;
    std::optional<Conversation> activeConversation() const;
    std::string activeConversationId() const;

    // Ids/titles/message counts only (no message content).
    std::vector<ConversationSummary> summaries() const;

    // Rolling summary accessors. Summary is stored separately from the
    // conversation message history and belongs to exactly one conversation ID.
    std::string getSummary(const std::string& conversationId) const;
    bool setSummary(const std::string& conversationId, const std::string& summary);
    bool deleteSummary(const std::string& conversationId);
    std::vector<std::pair<std::string, std::string>> summariesWithText() const;

    nlohmann::json conversationsJson() const;

    // Structural load warning (for example "some stored conversations were
    // invalid"). Never contains conversation content.
    std::string lastWarning() const;

    // Create a new conversation with the given title and profile.
    // If title is empty, a default title is generated.
    bool createConversation(const std::string& title,
                            const std::string& profileId,
                            const std::string& providerId,
                            const std::string& modelId,
                            std::string* newId,
                            std::string* error);

    // Switch the active conversation to the given id.
    bool setActiveConversation(const std::string& id, std::string* error);

    // Rename the conversation with the given id.
    bool renameConversation(const std::string& id,
                            const std::string& newTitle,
                            std::string* error);

    // Delete the conversation with the given id.
    // Returns false and fills `error` if the conversation does not exist,
    // is the only conversation, or deletion is refused.
    bool deleteConversation(const std::string& id, std::string* error);

    // Clear all messages from the conversation with the given id.
    bool clearConversation(const std::string& id, std::string* error);

    // Phase 9E productivity flags. Persisted with the conversation JSON via
    // the existing persist callback. Pinned conversations sort first in the
    // sidebar; archived ones are hidden unless explicitly shown.
    bool setPinned(const std::string& id, bool pinned, std::string* error);
    bool setArchived(const std::string& id, bool archived, std::string* error);

    // Phase 9E per-conversation AI selection. Empty arguments leave the
    // corresponding field unchanged. Persisted with the conversation JSON.
    bool setConversationAi(const std::string& id,
                           const std::string& profileId,
                           const std::string& providerId,
                           const std::string& modelId,
                           std::string* error);

    // Phase 9F-C per-conversation generation overrides. std::nullopt clears
    // the override so the global default applies. Persisted with the
    // conversation JSON.
    bool setConversationGeneration(const std::string& id,
                                   std::optional<double> temperature,
                                   std::optional<int> maxTokens,
                                   std::string* error);

    // Append one message to the conversation with the given id. The first user
    // message of a default-titled conversation also derives a short title from
    // its content. The change is persisted immediately; on a persistence
    // failure the conversation is rolled back and `error` is filled.
    bool appendMessage(const std::string& conversationId,
                       const ai::ChatMessage& message,
                       std::string* error);

    // Search conversations by title and message content.
    // Returns matching conversation ids.
    std::vector<std::string> searchConversations(const std::string& query,
                                                 bool searchTitlesOnly = true) const;

private:
    bool persistLocked();
    nlohmann::json conversationsJsonLocked() const;
    size_t indexOfLocked(const std::string& id) const;

    mutable std::mutex m_mutex;
    std::vector<Conversation> m_conversations;
    std::string m_activeId;
    PersistFn m_persist;
    std::string m_warning;
    bool m_initialized{false};
    // Phase 9D rolling summaries. One summary per conversation ID, stored
    // separately from the message history. Persisted in settings.json via
    // the m_persist callback.
    std::map<std::string, std::string> m_summaries;
};

} // namespace answered