#include "pch.h"
#include "ai/AiHttp.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace answered::ai {

namespace {

constexpr size_t kReadBufferSize = 8 * 1024;
constexpr DWORD kWatchdogPollMs = 20;

// RAII wrapper for WinHTTP handles owned by a single thread.
class WinHttpHandle
{
public:
    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET handle) : m_handle(handle) {}
    ~WinHttpHandle() { reset(); }

    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;

    HINTERNET get() const { return m_handle; }
    explicit operator bool() const { return m_handle != nullptr; }

    void reset(HINTERNET handle = nullptr)
    {
        if (m_handle != nullptr) {
            WinHttpCloseHandle(m_handle);
        }
        m_handle = handle;
    }

private:
    HINTERNET m_handle{nullptr};
};

std::wstring joinHeaders(const HttpRequest& request)
{
    std::wstring headers;
    if (!request.contentType.empty()) {
        headers += L"Content-Type: " + request.contentType + L"\r\n";
    }
    for (const HttpHeader& header : request.headers) {
        headers += header.name + L": " + header.value + L"\r\n";
    }
    return headers;
}

HttpResult makeResult(HttpOutcome outcome, DWORD error, std::string message)
{
    HttpResult result;
    result.outcome = outcome;
    result.win32Error = error;
    result.message = std::move(message);
    return result;
}

void parseRawHeaders(const std::wstring& raw, HttpResponseHead& head)
{
    size_t position = 0;
    bool firstLine = true;
    while (position < raw.size()) {
        size_t end = raw.find(L"\r\n", position);
        if (end == std::wstring::npos) {
            end = raw.size();
        }
        const std::wstring line = raw.substr(position, end - position);
        position = end + 2;

        if (firstLine) {
            firstLine = false;
            const size_t firstSpace = line.find(L' ');
            if (firstSpace != std::wstring::npos) {
                const size_t secondSpace = line.find(L' ', firstSpace + 1);
                if (secondSpace != std::wstring::npos) {
                    head.reason = line.substr(secondSpace + 1);
                }
            }
            continue;
        }
        if (line.empty()) {
            continue;
        }
        const size_t colon = line.find(L':');
        if (colon == std::wstring::npos) {
            continue;
        }
        std::wstring name = line.substr(0, colon);
        std::wstring value = line.substr(colon + 1);
        while (!value.empty() && (value.front() == L' ' || value.front() == L'\t')) {
            value.erase(value.begin());
        }
        head.headers.push_back(HttpHeader{ std::move(name), std::move(value) });
    }
}

} // namespace

HttpResult HttpClient::perform(const HttpRequest& request,
                               const CancellationToken& token,
                               const HttpTimeouts& timeouts,
                               const HttpHeadCallback& onHead,
                               const HttpDataCallback& onData)
{
    if (request.url.empty()) {
        return makeResult(HttpOutcome::InvalidRequest, ERROR_INVALID_PARAMETER, "Empty request URL");
    }

    // Crack the URL. WinHttpCrackUrl needs a writable buffer.
    std::vector<wchar_t> urlBuffer(request.url.begin(), request.url.end());
    urlBuffer.push_back(L'\0');

    URL_COMPONENTS components{};
    components.dwStructSize = sizeof(components);
    components.dwSchemeLength = static_cast<DWORD>(-1);
    components.dwHostNameLength = static_cast<DWORD>(-1);
    components.dwUrlPathLength = static_cast<DWORD>(-1);
    components.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(urlBuffer.data(), static_cast<DWORD>(request.url.size()), 0, &components)) {
        return makeResult(HttpOutcome::InvalidRequest, GetLastError(), "Could not parse the request URL");
    }

    const bool secure = (components.nScheme == INTERNET_SCHEME_HTTPS);
    if (!secure && components.nScheme != INTERNET_SCHEME_HTTP) {
        return makeResult(HttpOutcome::InvalidRequest, ERROR_INVALID_PARAMETER,
            "Only http:// and https:// URLs are supported");
    }

    const std::wstring host(components.lpszHostName, components.dwHostNameLength);
    const std::wstring path = std::wstring(components.lpszUrlPath, components.dwUrlPathLength) +
        std::wstring(components.lpszExtraInfo, components.dwExtraInfoLength);
    const INTERNET_PORT port = components.nPort != 0
        ? components.nPort
        : (secure ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT);

    WinHttpHandle session(WinHttpOpen(L"Answered/1.0",
        request.proxyMode == HttpProxyMode::Direct
            ? WINHTTP_ACCESS_TYPE_NO_PROXY
            : WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) {
        return makeResult(HttpOutcome::NetworkError, GetLastError(), "WinHttpOpen failed");
    }

    WinHttpSetTimeouts(session.get(), timeouts.resolveMs, timeouts.connectMs,
        timeouts.sendMs, std::max(timeouts.receiveMs, 1));

    WinHttpHandle connection(WinHttpConnect(session.get(), host.c_str(), port, 0));
    if (!connection) {
        return makeResult(HttpOutcome::NetworkError, GetLastError(), "Could not connect to the server");
    }

    // The request handle is shared with a watchdog thread that can close it to
    // abort a blocking synchronous WinHTTP call (the documented way to cancel
    // a synchronous WinHTTP operation). An atomic exchange guarantees the
    // handle is closed exactly once, by either the watchdog or the worker.
    std::shared_ptr<std::atomic<HINTERNET>> sharedHandle =
        std::make_shared<std::atomic<HINTERNET>>(WinHttpOpenRequest(connection.get(),
            request.method.empty() ? L"POST" : request.method.c_str(),
            path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            secure ? WINHTTP_FLAG_SECURE : 0));
    if (!sharedHandle->load()) {
        return makeResult(HttpOutcome::NetworkError, GetLastError(), "Could not create the HTTP request");
    }

    const ULONGLONG start = GetTickCount64();
    const ULONGLONG deadline = timeouts.receiveMs > 0
        ? start + static_cast<ULONGLONG>(timeouts.receiveMs)
        : 0;

    std::atomic<bool> transferDone{false};
    std::thread watchdog([&token, &sharedHandle, &transferDone, deadline] {
        while (!transferDone.load()) {
            const bool cancelled = token.isCancelled();
            const bool expired = deadline != 0 && GetTickCount64() >= deadline;
            if (cancelled || expired) {
                HINTERNET handle = sharedHandle->exchange(nullptr);
                if (handle != nullptr) {
                    WinHttpCloseHandle(handle);
                }
                return;
            }
            Sleep(kWatchdogPollMs);
        }
    });

    // Closes the request handle exactly once and joins the watchdog.
    struct TransferGuard {
        std::shared_ptr<std::atomic<HINTERNET>> handle;
        std::atomic<bool>& done;
        std::thread& watchdog;
        ~TransferGuard()
        {
            done.store(true);
            if (watchdog.joinable()) {
                watchdog.join();
            }
            HINTERNET remaining = handle->exchange(nullptr);
            if (remaining != nullptr) {
                WinHttpCloseHandle(remaining);
            }
        }
    } guard{ sharedHandle, transferDone, watchdog };

    // After an aborted call, decide whether it was cancellation or a timeout.
    auto abortReason = [&](HttpResult& result) {
        if (token.isCancelled()) {
            result.outcome = HttpOutcome::Cancelled;
            result.message = "Request cancelled";
        } else if (deadline != 0 && GetTickCount64() >= deadline) {
            result.outcome = HttpOutcome::TimedOut;
            result.message = "The request timed out";
        }
    };

    HINTERNET requestHandle = sharedHandle->load();
    const std::wstring headers = joinHeaders(request);
    if (!WinHttpSendRequest(requestHandle, headers.c_str(),
            headers.empty() ? 0 : static_cast<DWORD>(-1L),
            request.body.empty() ? nullptr : const_cast<char*>(request.body.data()),
            static_cast<DWORD>(request.body.size()),
            static_cast<DWORD>(request.body.size()), 0)) {
        HttpResult result = makeResult(HttpOutcome::NetworkError, GetLastError(),
            "Could not send the HTTP request");
        abortReason(result);
        return result;
    }

    requestHandle = sharedHandle->load();
    if (requestHandle == nullptr || !WinHttpReceiveResponse(requestHandle, nullptr)) {
        HttpResult result = makeResult(HttpOutcome::NetworkError, GetLastError(),
            "No response from the server");
        abortReason(result);
        return result;
    }

    HttpResult result;
    result.outcome = HttpOutcome::Ok;
    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (WinHttpQueryHeaders(requestHandle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX)) {
        result.head.status = static_cast<int>(statusCode);
    }

    DWORD rawSize = 0;
    WinHttpQueryHeaders(requestHandle, WINHTTP_QUERY_RAW_HEADERS_CRLF,
        WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &rawSize, WINHTTP_NO_HEADER_INDEX);
    if (rawSize > 0 && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
        std::wstring raw(rawSize / sizeof(wchar_t), L'\0');
        if (WinHttpQueryHeaders(requestHandle, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                WINHTTP_HEADER_NAME_BY_INDEX, raw.data(), &rawSize, WINHTTP_NO_HEADER_INDEX)) {
            parseRawHeaders(raw, result.head);
        }
    }

    if (onHead && !onHead(result.head)) {
        return makeResult(HttpOutcome::Cancelled, 0, "Transfer aborted by the consumer");
    }

    std::vector<char> buffer(kReadBufferSize);
    for (;;) {
        requestHandle = sharedHandle->load();
        if (requestHandle == nullptr) {
            abortReason(result);
            return result;
        }

        DWORD read = 0;
        if (!WinHttpReadData(requestHandle, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) {
            const DWORD error = GetLastError();
            if (error == ERROR_WINHTTP_TIMEOUT) {
                continue;
            }
            result.win32Error = error;
            result.message = "Reading the response failed";
            abortReason(result);
            if (result.outcome == HttpOutcome::Ok) {
                result.outcome = HttpOutcome::NetworkError;
            }
            return result;
        }
        if (read == 0) {
            return result; // end of the response body
        }
        if (onData && !onData(std::string_view(buffer.data(), read))) {
            return makeResult(HttpOutcome::Cancelled, 0, "Transfer aborted by the consumer");
        }
    }
}

} // namespace answered::ai
