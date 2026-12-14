#pragma once

#include <string>
#include <vector>
#include <windows.h>

#include "Logger.h"
#include "nlohmann/json.hpp"

namespace answered {

struct PlatformEntry {
    std::wstring m_id;
    std::wstring m_name;
    std::wstring m_category;
    std::wstring m_website;
    std::wstring m_supportedOS;
    std::wstring m_browserRequirements;
    std::wstring m_hardwareRequirements;
    std::wstring m_cameraRequirements;
    std::wstring m_microphoneRequirements;
    std::wstring m_screenRequirements;
    std::wstring m_documentation;
    std::wstring m_knownIssues;
    std::wstring m_verificationStatus;
    std::wstring m_lastVerification;
};

class PlatformDatabase
{
public:
    PlatformDatabase() = default;
    virtual ~PlatformDatabase() = default;

    bool initialize(const std::wstring& dbPath);
    void shutdown();

    std::vector<PlatformEntry> getPlatforms() const;
    std::vector<PlatformEntry> searchPlatforms(const std::wstring& searchTerm) const;
    std::vector<PlatformEntry> getPlatformsByCategory(const std::wstring& category) const;
    bool refresh();
    size_t getEntryCount() const;
    PlatformEntry getPlatformByID(const std::wstring& id) const;

private:
    void createDefaultDatabase();
    void loadDatabase();
    void saveDatabase();
    void addPlatform(const std::wstring& id, const std::wstring& name,
        const std::wstring& category, const std::wstring& website,
        const std::wstring& supportedOS, const std::wstring& browserRequirements,
        const std::wstring& hardwareRequirements, const std::wstring& cameraRequirements,
        const std::wstring& microphoneRequirements, const std::wstring& screenRequirements,
        const std::wstring& documentation, const std::wstring& knownIssues,
        const std::wstring& verificationStatus, const std::wstring& lastVerification);

    std::wstring m_dbPath;
    std::vector<PlatformEntry> m_platforms;
    size_t m_totalPlatformCount{0};
};

} // namespace answered