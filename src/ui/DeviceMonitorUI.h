#pragma once

#include <string>

#include "Logger.h"
#include "windows/DeviceMonitor.h"

namespace answered {

class DeviceMonitorUI
{
public:
    DeviceMonitorUI() = default;
    virtual ~DeviceMonitorUI() = default;

    void render(DeviceMonitor& monitor);

private:
};

} // namespace answered