#pragma once

#include <string>

#include "Logger.h"
#include "windows/ProcessExplorer.h"

namespace answered {

class ProcessExplorerUI
{
public:
    ProcessExplorerUI() = default;
    virtual ~ProcessExplorerUI() = default;

    void render(ProcessExplorer& explorer);

private:
};

} // namespace answered