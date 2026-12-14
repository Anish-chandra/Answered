#pragma once

#include <string>
#include <vector>
#include <windows.h>

#include "Logger.h"

namespace answered {

struct CaptureSource {
    std::wstring m_desktopName;
    int m_outputNum{0};
    bool m_isEnabled{true};
};

class CaptureManager
{
public:
    CaptureManager() = default;
    virtual ~CaptureManager() = default;

    void update();
    std::vector<CaptureSource> getSources() const;
    std::vector<CaptureSource> searchSources(const std::wstring& searchTerm) const;
    bool refresh();

private:
    std::vector<CaptureSource> m_captureSources;
};

} // namespace answered