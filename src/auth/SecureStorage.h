#pragma once

#include <string>
#include <windows.h>

#include "Logger.h"

namespace answered {

class SecureStorage
{
public:
    SecureStorage() = default;
    virtual ~SecureStorage() = default;

    bool saveToken(const std::wstring& service, const std::wstring& token);
    std::wstring retrieveToken(const std::wstring& service);
    bool removeToken(const std::wstring& service);

private:
    void secure_zero(std::wstring& str);

    std::wstring m_lastStoredService;
    std::wstring m_lastStoredToken;
};

} // namespace answered