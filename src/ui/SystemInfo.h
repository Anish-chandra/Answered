#pragma once

#include <string>

#include "Logger.h"
#include "windows/SystemInfo.h"

namespace answered {

class SystemInfoUI
{
public:
    SystemInfoUI() = default;
    virtual ~SystemInfoUI() = default;

    void render(SystemInfo& info);

private:
};

} // namespace answered