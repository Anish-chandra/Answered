#pragma once

#include <string>

namespace answered {

class Dashboard
{
public:
    Dashboard() = default;
    virtual ~Dashboard() = default;

    void render();

private:
};

} // namespace answered