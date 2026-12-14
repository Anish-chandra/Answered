#pragma once

#include <string>
#include <vector>
#include <windows.h>

#include "Logger.h"
#include "windows/DeviceMonitor.h"

namespace answered {

class MicrophoneManager
{
public:
    MicrophoneManager() = default;
    virtual ~MicrophoneManager() = default;

    void update();
    std::vector<DeviceInfo> getDevices() const;
    std::vector<DeviceInfo> searchDevices(const std::wstring& searchTerm) const;
    bool refresh();

private:
    std::vector<DeviceInfo> m_microphones;
};

} // namespace answered