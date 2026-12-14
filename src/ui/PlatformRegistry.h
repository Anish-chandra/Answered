#pragma once

#include <string>
#include <vector>

#include "Logger.h"
#include "platforms/PlatformDatabase.h"

namespace answered {

class PlatformRegistry
{
public:
    PlatformRegistry() = default;
    virtual ~PlatformRegistry() = default;

    void render(PlatformDatabase& db);

private:
};

} // namespace answered