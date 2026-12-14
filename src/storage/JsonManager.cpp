#include "pch.h"
#include "storage/JsonManager.h"

#include <windows.h>
#include <shlobj.h>
#include <fstream>
#include <sstream>
#include <iostream>
#include <filesystem>

#include "Utf8.h"

namespace answered {



std::wstring JsonManager::getAppDataDir()
{
    wchar_t appDataPath[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appDataPath))) {
        return std::wstring(appDataPath) + L"\\Answered";
    }
    return L"";
}

bool JsonManager::saveJson(const std::wstring& filePath, const nlohmann::json& data)
{
    // Ensure directory exists
    std::filesystem::path p(filePath);
    auto parent = p.parent_path();
    if (!std::filesystem::exists(parent)) {
        std::filesystem::create_directories(parent);
    }

    // Write to temp file first for atomic write (UTF-8 via narrow stream)
    std::string narrowPath = answered::to_utf8(filePath);
    std::string tempPath = narrowPath + ".tmp";
    std::ofstream tempFile(tempPath);
    if (!tempFile.is_open()) {
        Logger::get().error("Failed to open temp file for JSON write: " + tempPath);
        return false;
    }

    tempFile << data.dump(4) << std::endl;
    tempFile.close();

    // Atomic rename via MoveFileExW with replacement flags
    std::wstring wideTempPath = filePath + L".tmp";
    if (!MoveFileExW(wideTempPath.c_str(), filePath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        Logger::get().error("Failed to replace JSON file, error code: " + std::to_string(GetLastError()));
        return false;
    }
    return true;
}

nlohmann::json JsonManager::loadJson(const std::wstring& filePath)
{
    nlohmann::json data;

    if (!std::filesystem::exists(std::filesystem::path(filePath))) {
        Logger::get().warn("JSON file does not exist: " + answered::to_utf8(filePath));
        return data;
    }

    std::string narrowPath = answered::to_utf8(filePath);
    std::ifstream file(narrowPath);
    if (!file.is_open()) {
        Logger::get().error("Failed to open JSON file: " + narrowPath);
        return data;
    }

    try {
        file >> data;
    } catch (const std::exception& e) {
        Logger::get().error("Failed to parse JSON file: " + std::string(e.what()));
        // Attempt recovery
        data = recoverJson(filePath);
    }

    return data;
}

nlohmann::json JsonManager::recoverJson(const std::wstring& filePath)
{
    // Try to recover from a corrupted JSON file
    // Read the raw file and attempt to extract valid JSON
    nlohmann::json data;

    std::string narrowPath = answered::to_utf8(filePath);
    std::ifstream file(narrowPath);
    if (!file.is_open()) {
        return data;
    }

    // Read entire file content
    std::string content((std::istreambuf_iterator<char>(file)),
                        std::istreambuf_iterator<char>());

    // Try to find and extract JSON object/array
    // Simple approach: look for first '{' or '[' and last '}' or ']'
    size_t start = content.find_first_of("{[");
    size_t end = content.find_last_of("}]");

    if (start != std::string::npos && end != std::string::npos && end > start) {
        std::string potentialJSON = content.substr(start, end - start + 1);
        try {
            data = nlohmann::json::parse(potentialJSON);
        } catch (...) {
            // If recovery fails, return empty JSON
        }
    }

    return data;
}

// Phase 9F-F: the duplicate settings serializer that used to live here
// (writeSettings/readSettings/settingsToJson/jsonToSettings) was removed.
// ConfigManager::convertToJson/convertFromJson is the single authoritative
// settings serialization path (schema versioning, validation, atomic save,
// backup recovery and unknown-key preservation all live there). JsonManager
// remains a generic JSON file helper used by HistoryManager.

} // namespace answered
