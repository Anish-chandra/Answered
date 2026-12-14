#include "pch.h"
#include "Logger.h"

#include <chrono>
#include <ctime>
#include <fstream>
#include <sstream>
#include <iostream>
#include <filesystem>
#include <iomanip>

namespace answered {

// Define static members out of class - these provide the single Logger instance storage
Logger& Logger::get()
{
    static Logger instance;
    return instance;
}

void Logger::init(const std::string& logFilePath, LogLevel initialLevel)
{
    auto& instance = get();

    // Protect the path and stream against concurrent readers/loggers.
    std::lock_guard<std::mutex> lock(instance.m_fileMutex);
    instance.m_logLevel = initialLevel;
    instance.m_logFilePath = logFilePath;

    // Ensure log directory exists
    auto parent = std::filesystem::path(logFilePath).parent_path();
    if (!std::filesystem::exists(parent)) {
        std::filesystem::create_directories(parent);
    }

    // Open log file in append mode
    instance.m_logFile.open(logFilePath, std::ios::app);
    if (!instance.m_logFile.is_open()) {
        std::cerr << "Warning: Could not open log file: " << logFilePath << std::endl;
    }
}

void Logger::shutdown()
{
    auto& instance = get();
    std::lock_guard<std::mutex> lock(instance.m_fileMutex);
    if (instance.m_logFile.is_open()) {
        instance.m_logFile.close();
    }
}

void Logger::setLogLevel(LogLevel level)
{
    auto& instance = get();
    instance.m_logLevel = level;
}

Logger::LogLevel Logger::getLogLevel() const
{
    auto& instance = get();
    return instance.m_logLevel;
}

std::string Logger::getLogFilePath()
{
    auto& instance = get();
    std::lock_guard<std::mutex> lock(instance.m_fileMutex);
    return instance.m_logFilePath;
}

void Logger::setFileOutput(bool enabled)
{
    auto& instance = get();
    std::lock_guard<std::mutex> lock(instance.m_fileMutex);
    instance.m_outputToFile = enabled;
}

bool Logger::isFileOutputEnabled()
{
    auto& instance = get();
    std::lock_guard<std::mutex> lock(instance.m_fileMutex);
    return instance.m_outputToFile;
}

std::string Logger::logLevelToString(LogLevel level)
{
    switch (level) {
        case LogLevel::Debug:   return "DEBUG";
        case LogLevel::Info:    return "INFO ";
        case LogLevel::Warning: return "WARN ";
        case LogLevel::Error:   return "ERROR";
        default:              return "INFO ";
    }
}

void Logger::log(LogLevel level, const std::string& message)
{
    auto& instance = get();
    if (static_cast<int>(level) < static_cast<int>(instance.m_logLevel)) {
        return;
    }

    auto now = std::chrono::system_clock::now();
    auto time_t_now = std::chrono::system_clock::to_time_t(now);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

    // localtime_s writes into caller-owned storage, unlike std::localtime,
    // so concurrent log calls from different threads cannot race here.
    std::tm localTime{};
    std::ostringstream timestamp;
    if (localtime_s(&localTime, &time_t_now) == 0) {
        timestamp << std::put_time(&localTime, "%Y-%m-%d %H:%M:%S");
    } else {
        timestamp << "0000-00-00 00:00:00";
    }
    timestamp << '.' << std::setfill('0') << std::setw(3) << ms.count();

    std::string entry = timestamp.str() + " [" + logLevelToString(level) + "] " + message + "\n";

    // Output to console
    if (instance.m_outputToConsole) {
        std::lock_guard<std::mutex> lock(instance.m_consoleMutex);
        std::cout << entry;
    }

    // Output to file. The is_open check and the write are protected by the
    // same mutex so a concurrent shutdown() cannot close the stream between
    // them.
    if (instance.m_outputToFile) {
        std::lock_guard<std::mutex> lock(instance.m_fileMutex);
        if (instance.m_logFile.is_open()) {
            instance.m_logFile << entry;
            instance.m_logFile.flush();
        }
    }
}

void Logger::debug(const std::string& message)
{
    log(LogLevel::Debug, message);
}

void Logger::info(const std::string& message)
{
    log(LogLevel::Info, message);
}

void Logger::warn(const std::string& message)
{
    log(LogLevel::Warning, message);
}

void Logger::error(const std::string& message)
{
    log(LogLevel::Error, message);
}

// Define static data members out of class
// These are defined once and provide storage for the static members declared in the class
Logger::LogLevel Logger::m_logLevel{Logger::LogLevel::Info};
std::string Logger::m_logFilePath;
std::ofstream Logger::m_logFile;
bool Logger::m_outputToConsole{true};
bool Logger::m_outputToFile{true};
std::mutex Logger::m_consoleMutex;
std::mutex Logger::m_fileMutex;

} // namespace answered