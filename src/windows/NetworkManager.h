#pragma once

#include <string>
#include <vector>
#include <windows.h>

#include "Logger.h"

namespace answered {

struct AdapterInfo {
    std::wstring name;
    std::wstring description;
    std::vector<std::wstring> m_ipAddresses;
    std::vector<std::wstring> m_gateways;
    std::vector<std::wstring> m_dnsServers;
    std::wstring m_status;
};

class NetworkManager
{
public:
    NetworkManager() = default;
    virtual ~NetworkManager() = default;

    void update();
    std::vector<AdapterInfo> getAdapters() const;
    std::wstring getLocalIP() const;
    std::wstring getGateway() const;
    std::wstring getDNS() const;
    bool refresh();

private:
    std::vector<AdapterInfo> m_adapters;
    std::wstring m_localIP;
};

} // namespace answered