#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

namespace answered::ai {

// ---------------------------------------------------------------------------
// Roles for messages and conversations
// ---------------------------------------------------------------------------

enum class Role {
    User,
    Assistant,
    System
};

// A single message in a conversation.
struct ChatMessage {
    Role role{Role::User};
    std::string content;
};

// Binary image attached to a request. Carries the actual image bytes plus the
// sniffed MIME type and dimensions; a local file path is never part of the
// provider payload.
struct ImageAttachment {
    std::string mimeType;
    int width{0};
    int height{0};
    std::vector<unsigned char> bytes;

    bool valid() const { return !bytes.empty() && !mimeType.empty(); }
};

// ---------------------------------------------------------------------------
// Error category and info
// ---------------------------------------------------------------------------

// MissingApiKey and InvalidResponse are distinct names for the generic
// provider-error category. Both conditions are reported to the UI as provider
// errors, while callers that want to distinguish them can still read the
// ErrorInfo user message.
enum class ErrorCategory {
    Internal,
    Provider,
    Timeout,
    RateLimit,
    InvalidApiKey,
    Network,
    MissingApiKey = Provider,
    InvalidResponse = Provider
};

struct ErrorInfo {
    ErrorCategory category{ErrorCategory::Internal};
    int httpStatus{0};
    std::string detail;
    std::string userMessage;
    bool retryable{false};
    std::string providerCode;

    ErrorInfo() = default;

    // Providers construct structured errors as (category, user message, detail).
    ErrorInfo(ErrorCategory categoryValue, std::string message, std::string detailText)
        : category(categoryValue)
        , detail(std::move(detailText))
        , userMessage(std::move(message))
    {
    }

    // Providers that map an HTTP status also pass the status code.
    ErrorInfo(ErrorCategory categoryValue, std::string message, std::string detailText,
              int status)
        : category(categoryValue)
        , httpStatus(status)
        , detail(std::move(detailText))
        , userMessage(std::move(message))
    {
    }

    // A default-constructed ErrorInfo represents "no error".
    bool isError() const
    {
        return category != ErrorCategory::Internal || httpStatus != 0 ||
               !detail.empty() || !userMessage.empty() || !providerCode.empty();
    }
};

// ---------------------------------------------------------------------------
// Usage and completion status
// ---------------------------------------------------------------------------

struct Usage {
    std::optional<int> promptTokens;
    std::optional<int> completionTokens;
    std::optional<int> totalTokens;
};

struct CompletionStatus {
    enum class Type {
        Completed,
        Failed,
        Cancelled
    } type{Type::Completed};

    // Unscoped-style aliases kept for provider code written as
    // CompletionStatus::Completed.
    static constexpr Type Completed = Type::Completed;
    static constexpr Type Failed = Type::Failed;
    static constexpr Type Cancelled = Type::Cancelled;

    std::string text;
    int totalTokens{0};
};

// ---------------------------------------------------------------------------
// Response model (for stream completion)
// ---------------------------------------------------------------------------

struct Response {
    uint64_t requestId{0};
    std::string text;
    CompletionStatus::Type status{CompletionStatus::Type::Completed};
    std::string providerId;
    std::string model;
    Usage usage;
};

// ---------------------------------------------------------------------------
// Concrete event types produced by providers during streaming.
// ---------------------------------------------------------------------------

struct StreamStarted {
    uint64_t requestId{0};
    std::string providerId;
    std::string model;
};

struct StreamTextDelta {
    uint64_t requestId{0};
    std::string delta;
};

struct StreamError {
    uint64_t requestId{0};
    ErrorInfo error;
};

struct StreamCompleted {
    uint64_t requestId{0};
    Response response;
};

// StreamEvent is a tagged union so the UI thread can discriminate events
// without a std::variant. Callers use eventType(), eventRequestId() and the
// payload structs below. Providers may also push StreamTextDelta, StreamError
// and StreamCompleted values, which convert to StreamEvent.
struct StreamEvent {
    enum class Type {
        Started,
        TextDelta,
        Error,
        Completed,
        Cancelled
    } type{Type::Started};

    uint64_t requestId{0};

    struct StartedPayload {
        std::string providerId;
        std::string model;
    } started;

    struct TextDeltaPayload {
        std::string delta;
    } delta;

    // Wraps an ErrorInfo so consumers reach the structured error through
    // event.error.error and can return the ErrorPayload as ErrorInfo.
    struct ErrorPayload {
        ErrorInfo error;
    } error;

    struct CompletedPayload {
        std::string text;
        int totalTokens{0};
        std::string providerId;
        std::string model;
        CompletionStatus::Type type{CompletionStatus::Type::Completed};
    } completed;

    struct CancelledPayload {
        uint64_t requestId{0};
    } cancelled;

    StreamEvent() = default;

    StreamEvent(const StreamStarted& event)
    {
        type = Type::Started;
        requestId = event.requestId;
        started.providerId = event.providerId;
        started.model = event.model;
    }

    StreamEvent(StreamStarted&& event)
    {
        type = Type::Started;
        requestId = event.requestId;
        started.providerId = std::move(event.providerId);
        started.model = std::move(event.model);
    }

    StreamEvent(const StreamTextDelta& event)
    {
        type = Type::TextDelta;
        requestId = event.requestId;
        delta.delta = event.delta;
    }

    StreamEvent(StreamTextDelta&& event)
    {
        type = Type::TextDelta;
        requestId = event.requestId;
        delta.delta = std::move(event.delta);
    }

    StreamEvent(const StreamError& event)
    {
        type = Type::Error;
        requestId = event.requestId;
        error.error.category = event.error.category;
        error.error.httpStatus = event.error.httpStatus;
        error.error.detail = event.error.detail;
        error.error.userMessage = event.error.userMessage;
        error.error.retryable = event.error.retryable;
        error.error.providerCode = event.error.providerCode;
    }

    StreamEvent(StreamError&& event)
    {
        type = Type::Error;
        requestId = event.requestId;
        error.error.category = event.error.category;
        error.error.httpStatus = event.error.httpStatus;
        error.error.detail = std::move(event.error.detail);
        error.error.userMessage = std::move(event.error.userMessage);
        error.error.retryable = event.error.retryable;
        error.error.providerCode = std::move(event.error.providerCode);
    }

    StreamEvent(const StreamCompleted& event)
    {
        type = Type::Completed;
        requestId = event.requestId;
        completed.text = event.response.text;
        completed.totalTokens = event.response.usage.totalTokens.value_or(0);
        completed.providerId = event.response.providerId;
        completed.model = event.response.model;
        completed.type = event.response.status;
    }

    StreamEvent(StreamCompleted&& event)
    {
        type = Type::Completed;
        requestId = event.requestId;
        completed.text = std::move(event.response.text);
        completed.totalTokens = event.response.usage.totalTokens.value_or(0);
        completed.providerId = std::move(event.response.providerId);
        completed.model = std::move(event.response.model);
        completed.type = event.response.status;
    }
};

// Convenience: return the event's type.
inline StreamEvent::Type eventType(const StreamEvent& event) {
    return event.type;
}

// Convenience: extract requestId from any StreamEvent.
inline uint64_t eventRequestId(const StreamEvent& event) {
    return event.requestId;
}

// Convenience: set the requestId on any StreamEvent.
inline void setEventRequestId(StreamEvent& event, uint64_t requestId) {
    event.requestId = requestId;
}

// Convenience: get a pointer to the payload matching the event type.
// Returns nullptr if the type doesn't match.
inline void* eventPayload(StreamEvent& event) {
    switch (event.type) {
        case StreamEvent::Type::Started: return &event.started;
        case StreamEvent::Type::TextDelta: return &event.delta;
        case StreamEvent::Type::Error: return &event.error;
        case StreamEvent::Type::Completed: return &event.completed;
        case StreamEvent::Type::Cancelled: return &event.cancelled;
    }
    return nullptr;
}

// Convenience: const version.
inline const void* eventPayload(const StreamEvent& event) {
    switch (event.type) {
        case StreamEvent::Type::Started: return &event.started;
        case StreamEvent::Type::TextDelta: return &event.delta;
        case StreamEvent::Type::Error: return &event.error;
        case StreamEvent::Type::Completed: return &event.completed;
        case StreamEvent::Type::Cancelled: return &event.cancelled;
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// Cancellation token
// ---------------------------------------------------------------------------

class CancellationToken {
public:
    CancellationToken() = default;

    CancellationToken(const CancellationToken&) = delete;
    CancellationToken& operator=(const CancellationToken&) = delete;

    bool isCancelled() const;
    void cancel();

private:
    std::atomic<bool> m_cancelled{false};
};

// ---------------------------------------------------------------------------
// Request model
// ---------------------------------------------------------------------------

struct Request {
    uint64_t id{0};
    std::string conversationId;
    std::string providerId;
    std::string model;
    std::vector<ChatMessage> messages;
    std::string systemInstructions;
    std::optional<double> temperature;
    std::optional<int> maxTokens;
    nlohmann::json providerOptions;
    std::shared_ptr<CancellationToken> cancellation;
    int timeoutMs{60000};
    std::string userContext; // attachment-delimited context, "" if none
    // Image inputs (binary data, MIME type and dimensions). Providers that do
    // not support vision for the selected model must reject the request
    // instead of silently dropping or misinterpreting the images.
    std::vector<ImageAttachment> images;
};

// ---------------------------------------------------------------------------
// Conversation model
// ---------------------------------------------------------------------------

// Unique conversation identifier.
using ConversationId = std::string;

// Conversation stores metadata and its associated message history.
struct Conversation {
    Conversation() = default;

    Conversation(
        std::string id,
        std::string title,
        std::string profileId,
        std::string providerId,
        std::string modelId
    )
        : id(std::move(id))
        , title(std::move(title))
        , profileId(std::move(profileId))
        , providerId(std::move(providerId))
        , modelId(std::move(modelId))
        , createdAt(static_cast<uint64_t>(std::chrono::system_clock::now().time_since_epoch().count()))
        , updatedAt(createdAt)
    {}

    Conversation(Conversation&&) = default;
    Conversation& operator=(Conversation&&) = default;
    Conversation(const Conversation&) = default;
    Conversation& operator=(const Conversation&) = default;

    std::string id;
    std::string title;
    std::string profileId;
    std::string providerId;
    std::string modelId;
    std::vector<ChatMessage> messages;
    uint64_t createdAt{0};
    uint64_t updatedAt{0};
    bool isDefault{false};
    // Phase 9E productivity flags. Persisted with the conversation so the
    // sidebar can pin important conversations to the top and hide archived
    // ones without deleting them.
    bool pinned{false};
    bool archived{false};
    // Phase 9F-C per-conversation generation overrides. Empty means "use the
    // global default" (resolved by AiSettingsResolver).
    std::optional<double> temperature;
    std::optional<int> maxTokens;
};

// Generate a unique conversation ID.
inline ConversationId makeConversationId() {
    static std::atomic<uint64_t> counter{0};
    const uint64_t now = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    const uint64_t sequence = counter.fetch_add(1, std::memory_order_relaxed);
    return "conv-" + std::to_string(now) + "-" + std::to_string(sequence);
}

// Serialize a Conversation to JSON for persistent storage.
inline nlohmann::json conversationToJson(const Conversation& conversation) {
    nlohmann::json json;
    json["id"] = conversation.id;
    json["title"] = conversation.title;
    json["profileId"] = conversation.profileId;
    json["providerId"] = conversation.providerId;
    json["modelId"] = conversation.modelId;
    nlohmann::json messages = nlohmann::json::array();
    for (const auto& msg : conversation.messages) {
        nlohmann::json msgJson;
        msgJson["role"] = static_cast<int>(msg.role);
        msgJson["content"] = msg.content;
        messages.push_back(msgJson);
    }
    json["messages"] = messages;
    json["createdAt"] = conversation.createdAt;
    json["updatedAt"] = conversation.updatedAt;
    json["isDefault"] = conversation.isDefault;
    json["pinned"] = conversation.pinned;
    json["archived"] = conversation.archived;
    if (conversation.temperature.has_value()) {
        json["temperature"] = *conversation.temperature;
    }
    if (conversation.maxTokens.has_value()) {
        json["maxTokens"] = *conversation.maxTokens;
    }
    return json;
}

// Deserialize a Conversation from JSON storage.
inline bool conversationFromJson(const nlohmann::json& json, Conversation* conversation) {
    if (!json.is_object() || conversation == nullptr) {
        return false;
    }

    Conversation conv;
    conv.id = json.value("id", std::string(""));
    if (conv.id.empty()) {
        return false;
    }

    conv.title = json.value("title", std::string(""));
    conv.profileId = json.value("profileId", std::string(""));
    conv.providerId = json.value("providerId", std::string(""));
    conv.modelId = json.value("modelId", std::string(""));

    if (json.contains("messages") && json["messages"].is_array()) {
        for (const auto& msgJson : json["messages"]) {
            ChatMessage msg;
            msg.role = static_cast<Role>(msgJson.value("role", 0));
            msg.content = msgJson.value("content", std::string(""));
            conv.messages.push_back(msg);
        }
    }

    conv.createdAt = json.value("createdAt", uint64_t(0));
    conv.updatedAt = json.value("updatedAt", uint64_t(0));
    conv.isDefault = json.value("isDefault", false);
    conv.pinned = json.value("pinned", false);
    conv.archived = json.value("archived", false);
    if (json.contains("temperature") && json["temperature"].is_number()) {
        conv.temperature = json["temperature"].get<double>();
    }
    if (json.contains("maxTokens") && json["maxTokens"].is_number_integer()) {
        conv.maxTokens = json["maxTokens"].get<int>();
    }

    *conversation = std::move(conv);
    return true;
}

// ---------------------------------------------------------------------------
// Stored message for persistence
// ---------------------------------------------------------------------------

struct StoredMessage {
    std::string id;
    Role role{Role::User};
    std::string content;
    uint64_t createdAt{0};
};

// ---------------------------------------------------------------------------
// Provider forward declarations
// ---------------------------------------------------------------------------

class Provider;
class ProviderRegistry;
class CredentialStore;

// ---------------------------------------------------------------------------
// Http types (forward, defined in AiHttp.h)
// ---------------------------------------------------------------------------

struct HttpRequest;
struct HttpResponseHead;
enum class HttpOutcome;
struct HttpResult;
struct HttpHeader;
enum class HttpProxyMode;
struct HttpTimeouts;

} // namespace answered::ai
