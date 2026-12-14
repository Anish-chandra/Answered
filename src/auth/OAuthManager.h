#pragma once

#include <string>
#include <utility>
#include <windows.h>

#include "Logger.h"

namespace answered {

class OAuthManager
{
public:
    OAuthManager() = default;
    virtual ~OAuthManager() = default;

    bool initialize();
    void shutdown();
    bool isInitialized() const;

    // PKCE generation
    std::pair<std::wstring, std::wstring> generatePKCE();

    // OAuth flow
    bool startFlow(const std::wstring& provider, const std::wstring& clientId, const std::wstring& redirectUri);
    bool exchangeCodeForToken(const std::wstring& provider, const std::wstring& code);

    // PKCE getters
    std::wstring getPKCEVerifier() const;
    std::wstring getPKCEChallenge() const;

private:
    bool m_isInitialized{false};
    std::wstring m_pkceVerifier;
    std::wstring m_pkceChallenge;
};

} // namespace answered