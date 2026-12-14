#include "pch.h"
#include "storage/HistoryManager.h"

#include <windows.h>
#include <shlobj.h>
#include <fstream>
#include <sstream>
#include <iostream>
#include <filesystem>

#include "Utf8.h"
#include "storage/JsonManager.h"

namespace answered {



void HistoryManager::addDiagnostic(const DiagnosticRecord& record)
{
    m_history.push_back(record);

    // Persist to disk
    saveHistory();

    // Keep history manageable - keep last 1000 entries
    if (m_history.size() > 1000) {
        m_history.erase(m_history.begin(), m_history.end() - 1000);
    }
}

std::vector<DiagnosticRecord> HistoryManager::getHistory() const
{
    return m_history;
}

std::vector<DiagnosticRecord> HistoryManager::searchHistory(const std::wstring& searchTerm) const
{
    std::vector<DiagnosticRecord> results;
    if (searchTerm.empty()) {
        return getHistory();
    }

    for (const auto& record : m_history) {
        // Search in platform ID, result, and diagnostics
        std::wstring combined = record.m_platformId + L" " + record.m_result + L" " + record.m_diagnostics;
        std::wstring termLower = searchTerm;
        for (auto& c : termLower) c = static_cast<wchar_t>(::towlower(c));

        if (combined.find(termLower) != std::wstring::npos) {
            results.push_back(record);
        }
    }

    return results;
}

std::vector<DiagnosticRecord> HistoryManager::getPlatformHistory(const std::wstring& platformId) const
{
    std::vector<DiagnosticRecord> results;
    for (const auto& record : m_history) {
        if (record.m_platformId == platformId) {
            results.push_back(record);
        }
    }
    return results;
}

bool HistoryManager::refresh()
{
    // Reload from disk
    loadHistory();
    return !m_history.empty();
}

void HistoryManager::saveHistory()
{
    // Get app data directory
    wchar_t appDataPath[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appDataPath))) {
        std::wstring historyPath = std::wstring(appDataPath) + L"\\Answered\\diagnostic_history.json";
        
        nlohmann::json json = recordsToJson(m_history);
        std::string narrowPath = answered::to_utf8(historyPath);
        std::ofstream file(narrowPath);
        if (file.is_open()) {
            file << json.dump(4) << std::endl;
            file.close();
        }
    }
}

void HistoryManager::loadHistory()
{
    // Get app data directory
    wchar_t appDataPath[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appDataPath))) {
        std::wstring historyPath = std::wstring(appDataPath) + L"\\Answered\\diagnostic_history.json";
        
        m_history = jsonToRecords(JsonManager::loadJson(historyPath));
    }
}

std::vector<DiagnosticRecord> HistoryManager::jsonToRecords(const nlohmann::json& json)
{
    std::vector<DiagnosticRecord> records;
    
    if (json.is_array()) {
        for (const auto& item : json) {
            DiagnosticRecord record;
            if (item.contains("platform_id")) record.m_platformId = answered::from_utf8(item["platform_id"].get<std::string>());
            if (item.contains("windows_version")) record.m_windowsVersion = answered::from_utf8(item["windows_version"].get<std::string>());
            if (item.contains("ram_gb")) record.m_ramGB = item["ram_gb"].get<int>();
            if (item.contains("cpu_arch")) record.m_cpuArch = answered::from_utf8(item["cpu_arch"].get<std::string>());
            if (item.contains("gpu_name")) record.m_gpuName = answered::from_utf8(item["gpu_name"].get<std::string>());
            if (item.contains("result")) record.m_result = answered::from_utf8(item["result"].get<std::string>());
            if (item.contains("diagnostics")) record.m_diagnostics = answered::from_utf8(item["diagnostics"].get<std::string>());
            
            records.push_back(record);
        }
    }

    return records;
}

nlohmann::json HistoryManager::recordsToJson(const std::vector<DiagnosticRecord>& records)
{
    nlohmann::json json = nlohmann::json::array();

    for (const auto& record : records) {
        nlohmann::json entry;
        entry["platform_id"] = answered::to_utf8(record.m_platformId);
        entry["windows_version"] = answered::to_utf8(record.m_windowsVersion);
        entry["ram_gb"] = record.m_ramGB;
        entry["cpu_arch"] = answered::to_utf8(record.m_cpuArch);
        entry["gpu_name"] = answered::to_utf8(record.m_gpuName);
        entry["result"] = answered::to_utf8(record.m_result);
        entry["diagnostics"] = answered::to_utf8(record.m_diagnostics);
        json.push_back(entry);
    }

    return json;
}

} // namespace answered
