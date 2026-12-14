#pragma once

// Pure connection-test description shared by the WinHTTP implementation and
// the automated tests. No Windows or ImGui dependency.

#include <string>

namespace answered::ai {

enum class ConnectionAuth
{
    None,
    Bearer,
    AnthropicKey,
    GoogleKey
};

struct ConnectionEndpoint
{
    std::string host;
    unsigned short port{443};
    std::string path;
    ConnectionAuth auth{ConnectionAuth::Bearer};
    bool requiresApiKey{true};
    bool valid{false};
};

// Returns the documented base host and a lightweight models/tags path for a
// provider id (lower-case, as used by the provider registry). Unknown ids
// produce valid=false.
inline ConnectionEndpoint connectionEndpointFor(const std::string& providerId)
{
    ConnectionEndpoint endpoint;
    endpoint.valid = true;
    if (providerId == "openai") {
        endpoint.host = "api.openai.com";
        endpoint.path = "/v1/models";
        endpoint.auth = ConnectionAuth::Bearer;
    } else if (providerId == "groq") {
        endpoint.host = "api.groq.com";
        endpoint.path = "/openai/v1/models";
        endpoint.auth = ConnectionAuth::Bearer;
    } else if (providerId == "deepseek") {
        endpoint.host = "api.deepseek.com";
        endpoint.path = "/models";
        endpoint.auth = ConnectionAuth::Bearer;
    } else if (providerId == "z.ai" || providerId == "zai") {
        endpoint.host = "api.z.ai";
        endpoint.path = "/api/paas/v4/models";
        endpoint.auth = ConnectionAuth::Bearer;
    } else if (providerId == "anthropic") {
        endpoint.host = "api.anthropic.com";
        endpoint.path = "/v1/models";
        endpoint.auth = ConnectionAuth::AnthropicKey;
    } else if (providerId == "gemini") {
        endpoint.host = "generativelanguage.googleapis.com";
        endpoint.path = "/v1beta/models";
        endpoint.auth = ConnectionAuth::GoogleKey;
    } else if (providerId == "ollama") {
        endpoint.host = "127.0.0.1";
        endpoint.port = 11434;
        endpoint.path = "/api/tags";
        endpoint.auth = ConnectionAuth::None;
        endpoint.requiresApiKey = false;
    } else {
        endpoint.valid = false;
    }
    return endpoint;
}

struct ConnectionOutcome
{
    bool success{false};
    std::string message;
};

// Maps an HTTP status (or 0 for a transport failure) to a user-facing
// outcome. Messages never contain credentials or provider response bodies.
inline ConnectionOutcome classifyConnectionStatus(int httpStatus)
{
    ConnectionOutcome outcome;
    if (httpStatus >= 200 && httpStatus < 300) {
        outcome.success = true;
        outcome.message = "Connection successful.";
        return outcome;
    }
    switch (httpStatus) {
    case 0:
        outcome.message = "Network error: the provider could not be reached.";
        break;
    case 401:
        outcome.message = "Authentication failed: the API key was rejected.";
        break;
    case 403:
        outcome.message = "Access denied for this API key or model.";
        break;
    case 404:
        outcome.message = "Endpoint or model not found. Check the provider configuration.";
        break;
    case 408:
    case 504:
        outcome.message = "The connection timed out.";
        break;
    case 429:
        outcome.message = "Rate limited by the provider. Try again later.";
        break;
    default:
        if (httpStatus >= 500) {
            outcome.message = "Provider server error (HTTP " +
                std::to_string(httpStatus) + "). Try again later.";
        } else {
            outcome.message = "Connection failed (HTTP " +
                std::to_string(httpStatus) + ").";
        }
        break;
    }
    return outcome;
}

} // namespace answered::ai
