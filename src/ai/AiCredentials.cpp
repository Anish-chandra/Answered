#include "pch.h"
#include "ai/AiCredentials.h"

#include <windows.h>
#include <shlobj.h>

#include <cctype>
#include <filesystem>
#include <string>

#include "core/Utf8.h"

namespace answered::ai {

bool CredentialStore::isValidProviderId(const std::string& providerId)
{
    if (providerId.empty() || providerId.size() > 48) {
        return false;
    }
    for (char ch : providerId) {
        const bool allowed = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
            ch == '_' || ch == '-';
        if (!allowed) {
            return false;
        }
    }
    return true;
}

std::wstring CredentialStore::serviceName(const std::string& providerId)
{
    return L"ai_key_" + answered::from_utf8(providerId);
}

std::wstring CredentialStore::credentialFilePath(const std::string& providerId)
{
    wchar_t appDataPath[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appDataPath))) {
        return {};
    }
    return std::wstring(appDataPath) + L"\\Answered\\secure\\" + serviceName(providerId) + L".dat";
}

void CredentialStore::secureClear(std::string& value)
{
    if (!value.empty()) {
        SecureZeroMemory(value.data(), value.size());
    }
    value.clear();
}

bool CredentialStore::save(const std::string& providerId, const std::string& key)
{
    if (!isValidProviderId(providerId) || key.empty()) {
        Logger::get().warn("Credential save rejected (invalid provider id or empty key)");
        return false;
    }

    std::wstring wideKey = answered::from_utf8(key);
    bool saved = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        saved = m_storage.saveToken(serviceName(providerId), wideKey);
    }
    SecureZeroMemory(wideKey.data(), wideKey.size() * sizeof(wchar_t));
    wideKey.clear();
    return saved;
}

bool CredentialStore::exists(const std::string& providerId) const
{
    if (!isValidProviderId(providerId)) {
        return false;
    }
    const std::wstring path = credentialFilePath(providerId);
    if (path.empty()) {
        return false;
    }
    std::error_code error;
    return std::filesystem::exists(std::filesystem::path(path), error);
}

std::string CredentialStore::load(const std::string& providerId)
{
    if (!isValidProviderId(providerId)) {
        return {};
    }

    std::wstring wideKey;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        wideKey = m_storage.retrieveToken(serviceName(providerId));
    }
    if (wideKey.empty()) {
        return {};
    }

    // The stored blob includes the terminating null; strip it and any padding.
    while (!wideKey.empty() && wideKey.back() == L'\0') {
        wideKey.pop_back();
    }
    std::string key = answered::to_utf8(wideKey);
    SecureZeroMemory(wideKey.data(), wideKey.size() * sizeof(wchar_t));
    wideKey.clear();
    return key;
}

bool CredentialStore::remove(const std::string& providerId)
{
    if (!isValidProviderId(providerId)) {
        return false;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_storage.removeToken(serviceName(providerId));
}

} // namespace answered::ai
