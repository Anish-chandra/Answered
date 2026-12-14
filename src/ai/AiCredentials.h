#pragma once

#include <mutex>
#include <string>

#include "auth/SecureStorage.h"

namespace answered::ai {

// Provider API key storage backed by the existing DPAPI implementation in
// answered::SecureStorage.
//
// Keys are written as DPAPI-protected blobs to
// %APPDATA%\Answered\secure\ai_key_<provider>.dat and are never stored in
// settings.json, logged or shown in the UI (only "configured" or not).
class CredentialStore
{
public:
    CredentialStore() = default;
    ~CredentialStore() = default;

    CredentialStore(const CredentialStore&) = delete;
    CredentialStore& operator=(const CredentialStore&) = delete;

    // Stores or replaces the key for a provider.
    bool save(const std::string& providerId, const std::string& key);

    // True when a protected blob exists. Does not decrypt it.
    bool exists(const std::string& providerId) const;

    // Returns the key, or an empty string when none is stored.
    std::string load(const std::string& providerId);

    // Removes the stored key (safe when none exists).
    bool remove(const std::string& providerId);

    // Provider ids become file names, so only [a-z0-9_-] is accepted.
    static bool isValidProviderId(const std::string& providerId);

private:
    static std::wstring serviceName(const std::string& providerId);
    static std::wstring credentialFilePath(const std::string& providerId);
    static void secureClear(std::string& value);

    mutable std::mutex m_mutex; // SecureStorage is not thread-safe
    SecureStorage m_storage;
};

} // namespace answered::ai
