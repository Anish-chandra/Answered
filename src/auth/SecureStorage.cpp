#include "pch.h"
#include "auth/SecureStorage.h"

#include <windows.h>
#include <dpapi.h>
#include <shlobj.h>
#include <string>
#include <iostream>
#include <filesystem>
#include <fstream>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "crypt32.lib")

namespace answered {



bool SecureStorage::saveToken(const std::wstring& service, const std::wstring& token)
{
    if (service.empty() || token.empty()) {
        Logger::get().warn("Attempted to save empty service or token");
        return false;
    }

    // Get the length needed for the data blob
    DWORD dataLen = static_cast<DWORD>((token.length() + 1) * sizeof(wchar_t));

    // Use DPAPI to protect the token
    DATA_BLOB dataBlob{};
    dataBlob.cbData = dataLen;
    dataBlob.pbData = reinterpret_cast<BYTE*>(const_cast<wchar_t*>(token.c_str()));

    // Protect the data using DPAPI
    // Scope: Current user, Flags: none
    DATA_BLOB encryptedBlob{};
    BOOL success = CryptProtectData(
        &dataBlob,                        // Data to protect
        nullptr,                          // Description (optional)
        nullptr,                          // Entropy (optional - use null)
        nullptr,                          // Reserved (must be null)
        nullptr,                          // Flags (use default)
        CRYPTPROTECT_UI_FORBIDDEN,        // UI forbidden (no user interaction)
        &encryptedBlob);                  // Output encrypted data

    if (!success) {
        DWORD error = GetLastError();
        Logger::get().error("CryptProtectData failed, error: " + std::to_string(error));
        return false;
    }

    // Store the encrypted blob to a protected file under AppData
    wchar_t appDataPath[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appDataPath))) {
        std::wstring secureDir = std::wstring(appDataPath) + L"\\Answered\\secure";
        // Create every missing parent: on a fresh Windows profile
        // %APPDATA%\Answered does not exist yet (CreateDirectoryW only
        // creates the leaf).
        std::error_code directoryError;
        std::filesystem::create_directories(std::filesystem::path(secureDir),
                                            directoryError);
        if (directoryError) {
            Logger::get().error("Failed to create the secure storage directory: " +
                directoryError.message());
            LocalFree(encryptedBlob.pbData);
            return false;
        }

        std::wstring tokenFile = secureDir + L"\\" + service + L".dat";
        
        // Write encrypted blob to file
        std::ofstream tokenStream(answered::to_utf8(tokenFile), std::ios::binary);
        if (tokenStream.is_open()) {
            tokenStream.write(reinterpret_cast<const char*>(encryptedBlob.pbData), encryptedBlob.cbData);
            tokenStream.close();
        } else {
            Logger::get().error("Failed to write token file: " + answered::to_utf8(tokenFile));
            LocalFree(encryptedBlob.pbData);
            return false;
        }

        // Clean up local copy of encrypted data
        LocalFree(encryptedBlob.pbData);

        // Store service name (not the token) for reference
        m_lastStoredService = service;
        // Clear the token from memory since it's now on disk
        secure_zero(m_lastStoredToken);
        
        Logger::get().info("Token stored securely for service: " + answered::to_utf8(service));
        return true;
    }

    Logger::get().error("Failed to get AppData path");
    LocalFree(encryptedBlob.pbData);
    return false;
}

std::wstring SecureStorage::retrieveToken(const std::wstring& service)
{
    if (service.empty()) {
        Logger::get().warn("Attempted to retrieve token with empty service name");
        return L"";
    }

    // Read the encrypted blob from the protected file
    wchar_t appDataPath[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appDataPath))) {
        std::wstring secureDir = std::wstring(appDataPath) + L"\\Answered\\secure";
        std::wstring tokenFile = secureDir + L"\\" + service + L".dat";
        
        // Check if file exists
        if (std::filesystem::exists(std::filesystem::path(tokenFile))) {
            // Read encrypted blob from file
            std::ifstream tokenStream(answered::to_utf8(tokenFile), std::ios::binary);
            if (tokenStream.is_open()) {
                tokenStream.seekg(0, std::ios::end);
                size_t fileSize = tokenStream.tellg();
                tokenStream.seekg(0, std::ios::beg);
                
                std::vector<BYTE> encryptedData(fileSize);
                tokenStream.read(reinterpret_cast<char*>(encryptedData.data()), fileSize);
                tokenStream.close();
                
                // Decrypt using DPAPI
                DATA_BLOB inputBlob{};
                inputBlob.cbData = static_cast<DWORD>(fileSize);
                inputBlob.pbData = encryptedData.data();
                
                DATA_BLOB decryptedBlob{};
                BOOL result = CryptUnprotectData(
                    &inputBlob,                       // Encrypted data
                    nullptr,                          // Description (optional)
                    nullptr,                          // Entropy (optional - use null)
                    nullptr,                          // Reserved (must be null)
                    nullptr,                          // Prompt struct (optional)
                    0,                                // Flags (use default)
                    &decryptedBlob);                  // Output decrypted data
                
                if (result) {
                    // Convert decrypted data to string
                    std::wstring decryptedStr(
                        reinterpret_cast<const wchar_t*>(decryptedBlob.pbData),
                        decryptedBlob.cbData / sizeof(wchar_t));
                    
                    // Clean up decrypted data
                    LocalFree(decryptedBlob.pbData);
                    
                    // Store service name for reference
                    m_lastStoredService = service;
                    
                    Logger::get().info("Token retrieved for service: " + answered::to_utf8(service));
                    return decryptedStr;
                } else {
                    Logger::get().error("CryptUnprotectData failed");
                }
            }
        }
    }

    Logger::get().warn("No token found for service: " + answered::to_utf8(service));
    return L"";
}

bool SecureStorage::removeToken(const std::wstring& service)
{
    if (service.empty()) {
        return false;
    }

    // Get the file path and delete it
    wchar_t appDataPath[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appDataPath))) {
        std::wstring secureDir = std::wstring(appDataPath) + L"\\Answered\\secure";
        std::wstring tokenFile = secureDir + L"\\" + service + L".dat";
        
        // Try to delete the file (will fail if not exists, which is OK)
        if (DeleteFileW(tokenFile.c_str())) {
            // Clear any in-memory references
            m_lastStoredService.clear();
            secure_zero(m_lastStoredToken);
            Logger::get().info("Token removed for service: " + answered::to_utf8(service));
            return true;
        }
    }

    return false;
}

// Securely zero memory
void SecureStorage::secure_zero(std::wstring& str)
{
    // Securely wipe the string from memory
    volatile wchar_t* ptr = const_cast<volatile wchar_t*>(str.c_str());
    size_t len = str.length();
    for (size_t i = 0; i < len; i++) {
        ptr[i] = 0;
    }
    str.clear();
}

} // namespace answered
