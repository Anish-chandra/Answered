#pragma once

#include <string>

#include "Logger.h"
#include "auth/SupabaseClient.h"
#include "auth/OAuthManager.h"

namespace answered {

class Authentication
{
public:
    Authentication() = default;
    virtual ~Authentication() = default;

    void render(SupabaseClient& supabase, OAuthManager& oauth);

private:
    char m_supabaseKey[256]{};
    char m_clientId[256]{};
    char m_redirectUri[256]{};
};

} // namespace answered