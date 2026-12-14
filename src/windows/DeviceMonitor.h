#pragma once

#include <string>
#include <vector>
#include <windows.h>

#include "Logger.h"

namespace answered {

enum class DeviceType {
    Unknown,
    Camera,
    Microphone,
    Other
};

struct DeviceInfo {
    std::wstring name;
    DeviceType type;
};

class DeviceMonitor
{
public:
    DeviceMonitor() = default;
    virtual ~DeviceMonitor() = default;

    void update();
    std::vector<DeviceInfo> getDevices() const;
    std::vector<DeviceInfo> searchDevices(const std::wstring& searchTerm) const;
    bool refresh();

private:
    std::vector<DeviceInfo> m_devices;
};

} // namespace answered