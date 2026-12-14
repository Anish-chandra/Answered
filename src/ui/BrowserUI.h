#pragma once

#include <string>

#include "browser/WebViewManager.h"

namespace answered {

class BrowserUI
{
public:
    BrowserUI() = default;
    virtual ~BrowserUI() = default;

    void render(WebViewManager& browser);

private:
    bool submitAddress(WebViewManager& browser);

    char m_addressBuffer[2048]{};
    std::wstring m_lastKnownUrl;
    bool m_focusAddressBar{true};
};

} // namespace answered
