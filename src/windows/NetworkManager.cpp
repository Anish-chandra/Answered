#include "pch.h"
#include "windows/NetworkManager.h"

#include <iphlpapi.h>
#include <string>
#include <vector>

#include <iostream>

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")

namespace answered {

// Convert an ANSI string from the IP Helper API to wide for display.
static std::wstring toWide(const char* str)
{
    if (!str || !*str) return L"";
    int len = MultiByteToWideChar(CP_ACP, 0, str, -1, nullptr, 0);
    if (len <= 0) return L"";
    std::wstring wide(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_ACP, 0, str, -1, wide.data(), len);
    return wide;
}

void NetworkManager::update()
{
    m_adapters.clear();

    // Get interface table
    ULONG size{0};
    DWORD ret = GetAdaptersInfo(nullptr, &size);

    if (ret == ERROR_BUFFER_OVERFLOW || ret == ERROR_INSUFFICIENT_BUFFER) {
        std::vector<BYTE> buffer(size);
        PIP_ADAPTER_INFO pAdapterInfo = reinterpret_cast<PIP_ADAPTER_INFO>(buffer.data());
        ret = GetAdaptersInfo(pAdapterInfo, &size);

        if (ret == NO_ERROR) {
            PIP_ADAPTER_INFO pAdapter = pAdapterInfo;
            while (pAdapter) {
                AdapterInfo info{};

                // Adapter name
                info.name = toWide(pAdapter->AdapterName);

                // Description
                info.description = toWide(pAdapter->Description);

                // IP addresses
                IP_ADDR_STRING* ip = &pAdapter->IpAddressList;
                while (ip) {
                    info.m_ipAddresses.push_back(toWide(ip->IpAddress.String));
                    ip = ip->Next;
                }

                // Gateway
                IP_ADDR_STRING* gateway = &pAdapter->GatewayList;
                while (gateway) {
                    info.m_gateways.push_back(toWide(gateway->IpAddress.String));
                    gateway = gateway->Next;
                }

                m_adapters.push_back(info);
                pAdapter = pAdapter->Next;
            }
        }
    }

    // Get local IP address (first non-loopout IPv4)
    m_localIP = L"127.0.0.1"; // default
    {
        char hostName[256];
        if (gethostname(hostName, sizeof(hostName)) == 0) {
            struct hostent* hostEntry = gethostbyname(hostName);
            if (hostEntry && hostEntry->h_addr_list[0]) {
                in_addr* addr = reinterpret_cast<in_addr*>(hostEntry->h_addr_list[0]);
                m_localIP = toWide(inet_ntoa(*addr));
            }
        }
    }

    Logger::get().debug("Network enumeration complete, found " + std::to_string(m_adapters.size()) + " adapters");
}

std::vector<AdapterInfo> NetworkManager::getAdapters() const
{
    return m_adapters;
}

std::wstring NetworkManager::getLocalIP() const
{
    return m_localIP;
}

std::wstring NetworkManager::getGateway() const
{
    if (!m_adapters.empty()) {
        return m_adapters[0].m_gateways.empty() ? L"" : m_adapters[0].m_gateways[0];
    }
    return L"";
}

std::wstring NetworkManager::getDNS() const
{
    if (!m_adapters.empty()) {
        return m_adapters[0].m_dnsServers.empty() ? L"" : m_adapters[0].m_dnsServers[0];
    }
    return L"";
}

bool NetworkManager::refresh()
{
    m_adapters.clear();
    update();
    return !m_adapters.empty();
}

} // namespace answered