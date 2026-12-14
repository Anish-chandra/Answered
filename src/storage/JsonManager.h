#pragma once

#include <string>
#include <windows.h>

#include "Logger.h"
#include "core/ConfigManager.h"
#include "nlohmann/json.hpp"

namespace answered {

class JsonManager
{
public:
    JsonManager() = default;
    virtual ~JsonManager() = default;

    static std::wstring getAppDataDir();
    static bool saveJson(const std::wstring& filePath, const nlohmann::json& data);
    static nlohmann::json loadJson(const std::wstring& filePath);
    static nlohmann::json recoverJson(const std::wstring& filePath);

    // Settings serialization is owned exclusively by ConfigManager
    // (Phase 9F-F removed the duplicate serializer that lived here).

private:
};

} // namespace answered