#include "pch.h"
#include "auth/OAuthManager.h"

#include <windows.h>
#include <string>
#include <iostream>
#include <map>
#include <random>

namespace answered {



bool OAuthManager::initialize()
{
    // Initialize PKCE parameters and OAuth state
    m_isInitialized = true;
    Logger::get().info("OAuth manager initialized");
    return true;
}

void OAuthManager::shutdown()
{
    m_isInitialized = false;
    // Clear any stored PKCE verifiers
    m_pkceVerifier.clear();
    m_pkceChallenge.clear();
    Logger::get().info("OAuth manager shutdown");
}

bool OAuthManager::isInitialized() const
{
    return m_isInitialized;
}

// Generate PKCE verifier and challenge
std::pair<std::wstring, std::wstring> OAuthManager::generatePKCE()
{
    // Generate random verifier (43-128 characters, URL-safe base64)
    // In a real implementation, use CryptGenRandom or BCrypt
    std::wstring verifier;
    verifier.resize(32);
    
    // Fill with URL-safe random characters
    static const wchar_t charset[] = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<size_t> dist(0, (sizeof(charset) / sizeof(charset[0])) - 2);
    for (auto& c : verifier) {
        c = charset[dist(gen)];
    }

    // Generate challenge (SHA-256 hash of verifier, base64url encoded)
    // Simplified - in production use BCryptHash
    std::wstring challenge = verifier; // Placeholder

    return {verifier, challenge};
}

// Start OAuth flow for a provider
bool OAuthManager::startFlow(const std::wstring& provider, const std::wstring& clientId, const std::wstring& redirectUri)
{
    if (!m_isInitialized) {
        Logger::get().error("OAuth manager not initialized");
        return false;
    }

    // Generate PKCE parameters
    auto [verifier, challenge] = generatePKCE();
    m_pkceVerifier = verifier;
    m_pkceChallenge = challenge;

    // Construct the authorization URL
    std::wstring authURL;
    if (provider == L"supabase") {
        authURL = L"https://supabase.auth.url/v1/authorize";
    } else if (provider == L"openai") {
        authURL = L"https://auth.openai.com";
    } else if (provider == L"google") {
        authURL = L"https://accounts.google.com/o/oauth2/v2/auth";
    } else {
        authURL = L"https://example.com/oauth/authorize";
    }

    // Add parameters
    authURL += L"?client_id=" + clientId;
    authURL += L"&redirect_uri=" + redirectUri;
    authURL += L"&response_type=code";
    authURL += L"&scope=openid%20profile%20email";
    authURL += L"&code_challenge=" + challenge;
    authURL += L"&code_challenge_method=S256";

    Logger::get().info("OAuth flow started for provider: " + answered::to_utf8(provider));

    // In a real implementation, open the browser and handle the callback
    // For now, just log the URL
    // ShellExecuteW(nullptr, L"open", authURL.c_str(), nullptr, nullptr, SW_SHOWNORMAL);

    return true;
}

// Exchange authorization code for tokens
bool OAuthManager::exchangeCodeForToken(const std::wstring& provider, const std::wstring& code)
{
    if (!m_isInitialized) {
        Logger::get().error("OAuth manager not initialized");
        return false;
    }

    // In a real implementation, exchange the authorization code for tokens
    // via the provider's token endpoint
    Logger::get().info("Exchanging authorization code for token, provider: " + 
        answered::to_utf8(provider));

    return true;
}

// PKCE getters
std::wstring OAuthManager::getPKCEVerifier() const
{
    return m_pkceVerifier;
}

std::wstring OAuthManager::getPKCEChallenge() const
{
    return m_pkceChallenge;
}

} // namespace answered
