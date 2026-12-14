#pragma once

#include <string>

#include "Logger.h"
#include "windows/NetworkManager.h"

namespace answered {

class NetworkMonitorUI
{
public:
    NetworkMonitorUI() = default;
    virtual ~NetworkMonitorUI() = default;

    void render(NetworkManager& network);

private:
};

} // namespace answered