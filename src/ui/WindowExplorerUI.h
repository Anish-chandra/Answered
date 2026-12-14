#pragma once

#include <string>

#include "Logger.h"
#include "windows/WindowExplorer.h"

namespace answered {

class WindowExplorerUI
{
public:
    WindowExplorerUI() = default;
    virtual ~WindowExplorerUI() = default;

    void render(WindowEnumerator& enumerator);

private:
};

} // namespace answered