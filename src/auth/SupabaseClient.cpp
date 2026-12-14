#include "pch.h"
#include "auth/SupabaseClient.h"

#include <windows.h>
#include <string>
#include <iostream>

namespace answered {



bool SupabaseClient::initialize(const std::wstring& anonKey, const std::wstring& projectRef)
{
    m_anonKey = anonKey;
    m_projectRef = projectRef;

    // Validate the anon key is not empty
    if (m_anonKey.empty()) {
        Logger::get().error("Supabase anon key is empty");
        return false;
    }

    // Store project reference
    m_projectUrl = L"https://" + m_projectRef + L".supabase.co";

    Logger::get().info("Supabase client initialized for project: " + answered::to_utf8(m_projectRef));
    return true;
}

void SupabaseClient::shutdown()
{
    // Clean up - clear sensitive data from memory
    m_anonKey.clear();
    m_projectRef.clear();
    m_projectUrl.clear();
}

std::wstring SupabaseClient::getAuthURL() const
{
    return m_projectUrl + L"/auth/v1/signin";
}

std::wstring SupabaseClient::getProjectRef() const
{
    return m_projectRef;
}

std::wstring SupabaseClient::getAnonKey() const
{
    // Return a masked version for display
    if (m_anonKey.length() <= 4) {
        return std::wstring(m_anonKey.length(), L'*');
    }
    return m_anonKey.substr(0, 4) + std::wstring(m_anonKey.length() - 8, L'*') + m_anonKey.substr(m_anonKey.length() - 4);
}

bool SupabaseClient::signInAnonymously()
{
    // Construct the Supabase sign-in URL
    std::wstring url = getAuthURL() + L"?anon=" + m_anonKey;
    
    // In a real implementation, this would trigger the OAuth flow
    // For now, just log and return
    Logger::get().info("Anonymous sign-in URL: " + answered::to_utf8(url));
    return true;
}

bool SupabaseClient::signInWithOAuth(const std::wstring& provider)
{
    // Construct OAuth sign-in URL for the given provider
    std::wstring url = getAuthURL() + L"?provider=" + provider + L"&anon=" + m_anonKey;
    
    Logger::get().info("OAuth sign-in for provider: " + answered::to_utf8(provider) + 
        ", URL: " + answered::to_utf8(url));
    return true;
}

} // namespace answered
