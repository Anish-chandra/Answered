#pragma once

#include <string>
#include <vector>
#include <windows.h>

#include "Logger.h"
#include "nlohmann/json.hpp"

namespace answered {

struct DiagnosticRecord {
    std::wstring m_platformId;
    std::wstring m_windowsVersion;
    int m_ramGB;
    std::wstring m_cpuArch;
    std::wstring m_gpuName;
    std::wstring m_result;
    std::wstring m_diagnostics;
};

class HistoryManager
{
public:
    HistoryManager() = default;
    virtual ~HistoryManager() = default;

    void addDiagnostic(const DiagnosticRecord& record);
    std::vector<DiagnosticRecord> getHistory() const;
    std::vector<DiagnosticRecord> searchHistory(const std::wstring& searchTerm) const;
    std::vector<DiagnosticRecord> getPlatformHistory(const std::wstring& platformId) const;
    bool refresh();

private:
    std::vector<DiagnosticRecord> m_history;

    void saveHistory();
    void loadHistory();
    std::vector<DiagnosticRecord> jsonToRecords(const nlohmann::json& json);
    nlohmann::json recordsToJson(const std::vector<DiagnosticRecord>& records);
};

} // namespace answered