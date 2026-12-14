#pragma once

#include <string>
#include <mutex>
#include <fstream>
#include <chrono>
#include <iomanip>
#include <iostream>

namespace answered {

class Logger
{
public:
    enum class LogLevel {
        Debug = 0,
        Info = 1,
        Warning = 2,
        Error = 3
    };

    static Logger& get();

    static void init(const std::string& logFilePath, LogLevel initialLevel = LogLevel::Info);
    static void shutdown();

    static void setLogLevel(LogLevel level);
    LogLevel getLogLevel() const;

    // Enables or disables writing to the log file at runtime.
    static void setFileOutput(bool enabled);
    static bool isFileOutputEnabled();

    // Path of the active log file. Returns an empty string before init().
    static std::string getLogFilePath();

    static void debug(const std::string& message);
    static void info(const std::string& message);
    static void warn(const std::string& message);
    static void error(const std::string& message);

    static std::string logLevelToString(LogLevel level);

private:
    Logger() = default;
    ~Logger() = default;

    static void log(LogLevel level, const std::string& message);

    static LogLevel m_logLevel;
    static std::string m_logFilePath;
    static std::ofstream m_logFile;
    static bool m_outputToConsole;
    static bool m_outputToFile;

    static std::mutex m_consoleMutex;
    static std::mutex m_fileMutex;
};

} // namespace answered