#pragma once

#include <string>
#include <vector>

#include "Logger.h"
#include "platforms/CompatibilityEngine.h"
#include "platforms/PlatformDatabase.h"

namespace answered {

class CompatibilityScanner
{
public:
    CompatibilityScanner() = default;
    virtual ~CompatibilityScanner() = default;

    void render(CompatibilityEngine& engine, PlatformDatabase& db);

private:
};

} // namespace answered