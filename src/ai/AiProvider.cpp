#include "pch.h"
#include "ai/AiProvider.h"

#include <windows.h>
#include <winhttp.h>

#include <iterator>
#include <string>

#include "ai/ConnectionTest.h"

#pragma comment(lib, "winhttp.lib")

namespace answered::ai {

namespace {

std::wstring widenAscii(const std::string& value)
{
    return std::wstring(value.begin(), value.end());
}

void closeHandle(HINTERNET& handle)
{
    if (handle != nullptr) {
        WinHttpCloseHandle(handle);
        handle = nullptr;
    }
}

// Zeroes a secret wide string on scope exit.
struct WideSecret
{
    explicit WideSecret(std::wstring text) : value(std::move(text)) {}
    ~WideSecret()
    {
        if (!value.empty()) {
            SecureZeroMemory(value.data(), value.size() * sizeof(wchar_t));
        }
    }
    WideSecret(const WideSecret&) = delete;
    WideSecret& operator=(const WideSecret&) = delete;

    std::wstring value;
};

} // namespace

// Performs one real HTTP GET against the provider's models/tags endpoint.
// Only called after the user explicitly presses "Test connection". The key is
// used for the request header only; it is never logged or copied into the
// result.
ConnectionTestResult testProviderConnection(const std::string& providerId,
                                            const std::string& modelId,
                                            const std::string& apiKey)
{
    ConnectionTestResult result;
    result.provider = providerId;
    result.model = modelId;

    const ConnectionEndpoint endpoint = connectionEndpointFor(providerId);
    if (!endpoint.valid) {
        result.error = "Unknown provider.";
        return result;
    }
    if (endpoint.requiresApiKey && apiKey.empty()) {
        result.error = "No API key is configured for " + providerId + ".";
        return result;
    }

    HINTERNET session = WinHttpOpen(L"Answered/1.0",
                                    endpoint.requiresApiKey
                                        ? WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
                                        : WINHTTP_ACCESS_TYPE_NO_PROXY,
                                    WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == nullptr) {
        result.error = "Could not initialize the network session.";
        return result;
    }

    const DWORD timeoutMs = 8000;
    WinHttpSetTimeouts(session, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    HINTERNET connect = WinHttpConnect(session, widenAscii(endpoint.host).c_str(),
                                       endpoint.port, 0);
    if (connect == nullptr) {
        closeHandle(session);
        result.error = "Could not connect to the provider endpoint.";
        return result;
    }

    const DWORD flags = endpoint.port == INTERNET_DEFAULT_HTTPS_PORT
        ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = WinHttpOpenRequest(connect, L"GET",
                                           widenAscii(endpoint.path).c_str(),
                                           nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (request == nullptr) {
        closeHandle(connect);
        closeHandle(session);
        result.error = "Could not create the connection request.";
        return result;
    }

    bool headersOk = true;
    WideSecret key(widenAscii(apiKey));
    switch (endpoint.auth) {
    case ConnectionAuth::Bearer: {
        const std::wstring header = L"Authorization: Bearer " + key.value;
        headersOk = WinHttpAddRequestHeaders(request, header.c_str(),
            static_cast<DWORD>(header.size()),
            WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE) != FALSE;
        break;
    }
    case ConnectionAuth::AnthropicKey: {
        const std::wstring header = L"x-api-key: " + key.value;
        headersOk = WinHttpAddRequestHeaders(request, header.c_str(),
            static_cast<DWORD>(header.size()),
            WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE) != FALSE;
        static const wchar_t version[] = L"anthropic-version: 2023-06-01";
        headersOk = headersOk && WinHttpAddRequestHeaders(request, version,
            static_cast<DWORD>(std::size(version) - 1),
            WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE) != FALSE;
        break;
    }
    case ConnectionAuth::GoogleKey: {
        const std::wstring header = L"x-goog-api-key: " + key.value;
        headersOk = WinHttpAddRequestHeaders(request, header.c_str(),
            static_cast<DWORD>(header.size()),
            WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE) != FALSE;
        break;
    }
    case ConnectionAuth::None:
        break;
    }

    if (!headersOk) {
        closeHandle(request);
        closeHandle(connect);
        closeHandle(session);
        result.error = "Could not prepare the authentication header.";
        return result;
    }

    const BOOL sent = WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                        WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (!sent) {
        const DWORD code = GetLastError();
        result.error = code == ERROR_WINHTTP_TIMEOUT
            ? "The connection timed out."
            : "Network error: the provider could not be reached.";
    } else if (!WinHttpReceiveResponse(request, nullptr)) {
        const DWORD code = GetLastError();
        result.error = code == ERROR_WINHTTP_TIMEOUT
            ? "The connection timed out."
            : "Network error: no response was received.";
    } else {
        DWORD status = 0;
        DWORD statusSize = sizeof(status);
        if (!WinHttpQueryHeaders(request,
                                 WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                                 WINHTTP_NO_HEADER_INDEX)) {
            result.error = "Could not read the HTTP status.";
        } else {
            const ConnectionOutcome outcome = classifyConnectionStatus(
                static_cast<int>(status));
            result.success = outcome.success;
            result.error = outcome.success ? std::string{} : outcome.message;
        }
    }

    closeHandle(request);
    closeHandle(connect);
    closeHandle(session);
    return result;
}

} // namespace answered::ai
