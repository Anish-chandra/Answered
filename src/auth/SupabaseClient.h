#pragma once

#include <string>
#include <windows.h>

#include "Logger.h"

namespace answered {

class SupabaseClient
{
public:
    SupabaseClient() = default;
    virtual ~SupabaseClient() = default;

    bool initialize(const std::wstring& anonKey, const std::wstring& projectRef);
    void shutdown();

    std::wstring getAuthURL() const;
    std::wstring getProjectRef() const;
    std::wstring getAnonKey() const;

    bool signInAnonymously();
    bool signInWithOAuth(const std::wstring& provider);

private:
    std::wstring m_anonKey;
    std::wstring m_projectRef;
    std::wstring m_projectUrl;
};

} // namespace answered