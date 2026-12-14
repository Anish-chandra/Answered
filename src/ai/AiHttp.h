#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "ai/AiTypes.h"

namespace answered::ai {

struct HttpHeader {
    std::wstring name;
    std::wstring value;
};

enum class HttpProxyMode {
    System, // WinHTTP/system proxy configuration
    Direct  // bypass proxy (e.g. local model endpoints)
};

struct HttpRequest {
    std::wstring url;
    // HTTP method. Defaults to POST so every existing provider is unchanged;
    // local model discovery uses GET.
    std::wstring method{L"POST"};
    std::vector<HttpHeader> headers;
    std::string body;
    std::wstring contentType{L"application/json"};
    HttpProxyMode proxyMode{HttpProxyMode::System};
};

struct HttpTimeouts {
    int resolveMs{5000};
    int connectMs{10000};
    int sendMs{15000};
    int receiveMs{60000}; // overall response deadline (0 = no deadline)
};

struct HttpResponseHead {
    int status{0};
    std::wstring reason;
    std::vector<HttpHeader> headers;
};

enum class HttpOutcome {
    Ok,             // transport finished; status may still be an HTTP error
    Cancelled,      // token was set while the operation was in progress
    TimedOut,       // overall receive deadline expired
    NetworkError,   // name resolution, connect, TLS, socket or protocol failure
    InvalidRequest  // malformed URL or request
};

struct HttpResult {
    HttpOutcome outcome{HttpOutcome::NetworkError};
    HttpResponseHead head;
    DWORD win32Error{0};
    std::string message;
};

// Called once after the response headers arrive. Return false to abort.
using HttpHeadCallback = std::function<bool(const HttpResponseHead&)>;

// Called for every raw chunk of the response body as it arrives. Return false
// to abort the transfer.
using HttpDataCallback = std::function<bool(std::string_view)>;

// Minimal synchronous WinHTTP client used by the AI engine worker thread.
//
// Cancellation design: a watchdog thread shares the request handle with the
// worker through an atomic. On cancellation or when the overall deadline
// expires it closes the handle, which aborts a blocking synchronous WinHTTP
// call - the documented way to cancel synchronous WinHTTP operations. An
// atomic exchange guarantees the handle is closed exactly once. Cancellation
// latency is therefore the watchdog poll interval (~20 ms) plus the time the
// aborted call needs to return - it is not advertised as instantaneous.
//
// The transport exposes raw incremental bytes only: SSE/NDJSON framing is the
// provider layer's responsibility.
class HttpClient
{
public:
    static HttpResult perform(const HttpRequest& request,
                              const CancellationToken& token,
                              const HttpTimeouts& timeouts,
                              const HttpHeadCallback& onHead,
                              const HttpDataCallback& onData);
};

} // namespace answered::ai
