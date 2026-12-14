#include "pch.h"
#include "ui/Logs.h"

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <iterator>
#include <string_view>
#include <utility>

#include "core/Logger.h"
#include "core/Utf8.h"

namespace answered {

namespace {

constexpr std::size_t kMaxEntries = 2000;
constexpr std::size_t kMaxTailBytes = 512 * 1024;
constexpr std::size_t kMaxReadBytes = 256 * 1024;
constexpr std::size_t kHeaderBytes = 64;
constexpr std::size_t kMaxLineBytes = 8 * 1024;
constexpr std::size_t kMaxQueuedUpdates = 8;
constexpr auto kPollInterval = std::chrono::milliseconds(300);

const ImVec4 kLogLive(0.30f, 0.80f, 0.68f, 1.00f);
const ImVec4 kLogWarning(0.95f, 0.78f, 0.35f, 1.00f);
const ImVec4 kLogError(0.95f, 0.45f, 0.45f, 1.00f);
const ImVec4 kLogDebug(0.62f, 0.62f, 0.68f, 1.00f);

struct ParsedLogLine {
    std::string timestamp;
    std::string level{"OTHER"};
    std::string message;
    int severity{4};
};

std::string trimAscii(std::string_view text)
{
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

std::string toUpperAscii(std::string_view text)
{
    std::string result;
    result.reserve(text.size());
    for (char ch : text) {
        result.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
    }
    return result;
}

std::string toLowerAscii(std::string_view text)
{
    std::string result;
    result.reserve(text.size());
    for (char ch : text) {
        result.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return result;
}

bool containsCaseInsensitive(const std::string& haystack, const std::string& lowerNeedle)
{
    if (lowerNeedle.empty()) {
        return true;
    }
    if (haystack.size() < lowerNeedle.size()) {
        return false;
    }

    const std::size_t limit = haystack.size() - lowerNeedle.size();
    for (std::size_t start = 0; start <= limit; ++start) {
        bool match = true;
        for (std::size_t index = 0; index < lowerNeedle.size(); ++index) {
            const char ch = static_cast<char>(
                std::tolower(static_cast<unsigned char>(haystack[start + index])));
            if (ch != lowerNeedle[index]) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

std::string win32ErrorMessage(DWORD errorCode)
{
    wchar_t* buffer = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        errorCode,
        0,
        reinterpret_cast<LPWSTR>(&buffer),
        0,
        nullptr);

    std::string text;
    if (length > 0 && buffer != nullptr) {
        text = to_utf8(std::wstring(buffer, length));
    }
    if (buffer != nullptr) {
        LocalFree(buffer);
    }

    while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ')) {
        text.pop_back();
    }
    return text;
}

ParsedLogLine parseLogLine(std::string_view line)
{
    ParsedLogLine result;
    if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
    }

    bool truncated = false;
    if (line.size() > kMaxLineBytes) {
        line = line.substr(0, kMaxLineBytes);
        truncated = true;
    }

    // Tolerate a UTF-8 BOM if another editor added one.
    if (line.size() >= 3 &&
        static_cast<unsigned char>(line[0]) == 0xEF &&
        static_cast<unsigned char>(line[1]) == 0xBB &&
        static_cast<unsigned char>(line[2]) == 0xBF) {
        line.remove_prefix(3);
    }

    const std::size_t levelStart = line.find(" [");
    const std::size_t levelEnd = levelStart == std::string_view::npos
        ? std::string_view::npos
        : line.find("] ", levelStart + 2);

    if (levelStart != std::string_view::npos && levelEnd != std::string_view::npos) {
        result.timestamp = std::string(line.substr(0, levelStart));
        const std::string rawLevel = trimAscii(line.substr(levelStart + 2, levelEnd - levelStart - 2));
        const std::string upperLevel = toUpperAscii(rawLevel);
        if (upperLevel == "DEBUG") {
            result.level = "DEBUG";
            result.severity = 0;
        } else if (upperLevel == "INFO") {
            result.level = "INFO";
            result.severity = 1;
        } else if (upperLevel == "WARN" || upperLevel == "WARNING") {
            result.level = "WARN";
            result.severity = 2;
        } else if (upperLevel == "ERROR") {
            result.level = "ERROR";
            result.severity = 3;
        } else {
            result.level = rawLevel.empty() ? "OTHER" : rawLevel;
            result.severity = 4;
        }
        result.message = std::string(line.substr(levelEnd + 2));
    } else {
        result.message = std::string(line);
    }

    if (truncated) {
        result.message += " [truncated]";
    }
    return result;
}

struct HandleCloser {
    HANDLE handle{INVALID_HANDLE_VALUE};
    ~HandleCloser()
    {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
    }
};

bool readFileRange(HANDLE file, std::uint64_t offset, std::size_t length, std::string& data)
{
    data.clear();
    if (length == 0) {
        return true;
    }

    LARGE_INTEGER position{};
    position.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(file, position, nullptr, FILE_BEGIN)) {
        return false;
    }

    data.resize(length);
    std::size_t total = 0;
    while (total < length) {
        const DWORD request = static_cast<DWORD>(std::min<std::size_t>(length - total, 64 * 1024));
        DWORD received = 0;
        if (!ReadFile(file, data.data() + total, request, &received, nullptr)) {
            data.clear();
            return false;
        }
        if (received == 0) {
            break;
        }
        total += received;
    }

    data.resize(total);
    return true;
}

ImVec4 levelColor(int severity)
{
    switch (severity) {
    case 0: return kLogDebug;
    case 2: return kLogWarning;
    case 3: return kLogError;
    default: return ImGui::GetStyleColorVec4(ImGuiCol_Text);
    }
}

} // namespace

Logs::~Logs()
{
    shutdown();
}

void Logs::initialize()
{
    if (m_workerStarted) {
        return;
    }

    wchar_t overridePath[32768]{};
    const DWORD capacity = static_cast<DWORD>(sizeof(overridePath) / sizeof(overridePath[0]));
    const DWORD length = GetEnvironmentVariableW(L"ANSWERED_LOG_VIEWER_PATH", overridePath, capacity);
    if (length > 0 && length < capacity) {
        m_logPath = to_utf8(std::wstring(overridePath, length));
    } else {
        m_logPath = Logger::getLogFilePath();
    }

    m_stopRequested.store(false);
    m_pausedWorker.store(false);
    m_refreshRequested.store(true);

    try {
        m_worker = std::thread(&Logs::workerLoop, this);
        m_workerStarted = true;
    } catch (...) {
        m_workerStarted = false;
        m_statusKnown = true;
        m_fileAvailable = false;
        m_error = "Could not start the background log reader.";
    }
}

void Logs::shutdown()
{
    m_stopRequested.store(true);
    m_workerCv.notify_all();
    if (m_worker.joinable()) {
        m_worker.join();
    }
    m_workerStarted = false;
}

void Logs::workerLoop()
{
    bool firstPoll = true;
    while (!m_stopRequested.load()) {
        const bool refreshRequested = m_refreshRequested.exchange(false);
        const bool forceReload = firstPoll || refreshRequested;
        firstPoll = false;

        if (!m_pausedWorker.load() || forceReload) {
            pollFile(forceReload);
        }

        std::unique_lock<std::mutex> lock(m_workerMutex);
        m_workerCv.wait_for(lock, kPollInterval, [this] {
            return m_stopRequested.load();
        });
    }
}

void Logs::pollFile(bool forceReload)
{
    {
        std::lock_guard<std::mutex> lock(m_updatesMutex);
        if (m_updates.size() >= kMaxQueuedUpdates) {
            return;
        }
    }

    auto reportStatus = [this](bool available, const std::string& error) {
        const bool changed = !m_lastPostedStatusKnown ||
            m_lastPostedAvailable != available ||
            m_lastPostedError != error;
        if (!changed) {
            return;
        }

        Update update;
        update.error = error;
        update.fileAvailable = available;
        update.statusKnown = true;
        if (postUpdate(std::move(update))) {
            m_lastPostedStatusKnown = true;
            m_lastPostedAvailable = available;
            m_lastPostedError = error;
        }
    };

    if (m_logPath.empty()) {
        reportStatus(false, "The application log path is not available.");
        return;
    }

    const std::wstring widePath = from_utf8(m_logPath);
    HandleCloser file;
    file.handle = CreateFileW(
        widePath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr);

    if (file.handle == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        std::string message;
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            message = "The log file does not exist yet.";
        } else {
            message = "The log file could not be opened.";
            const std::string detail = win32ErrorMessage(error);
            if (!detail.empty()) {
                message += " " + detail;
            }
        }
        message += " (error " + std::to_string(error) + ")";
        reportStatus(false, message);
        return;
    }

    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.handle, &info)) {
        const DWORD error = GetLastError();
        std::string message = "The log file details could not be read.";
        const std::string detail = win32ErrorMessage(error);
        if (!detail.empty()) {
            message += " " + detail;
        }
        message += " (error " + std::to_string(error) + ")";
        reportStatus(false, message);
        return;
    }

    const std::uint64_t size =
        (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) |
        static_cast<std::uint64_t>(info.nFileSizeLow);

    std::string header;
    if (size > 0) {
        const std::size_t headerSize = static_cast<std::size_t>(std::min<std::uint64_t>(size, kHeaderBytes));
        if (!readFileRange(file.handle, 0, headerSize, header)) {
            const DWORD error = GetLastError();
            std::string message = "The log file could not be read.";
            const std::string detail = win32ErrorMessage(error);
            if (!detail.empty()) {
                message += " " + detail;
            }
            message += " (error " + std::to_string(error) + ")";
            reportStatus(false, message);
            return;
        }
    }

    reportStatus(true, "");

    const bool identityChanged =
        !m_fileState.initialized ||
        m_fileState.volumeSerial != info.dwVolumeSerialNumber ||
        m_fileState.fileIndexHigh != info.nFileIndexHigh ||
        m_fileState.fileIndexLow != info.nFileIndexLow ||
        m_fileState.header != header ||
        size < m_fileState.offset;

    const bool reload = forceReload || identityChanged;
    if (reload) {
        const std::uint64_t start = size > kMaxTailBytes ? size - kMaxTailBytes : 0;
        std::string data;
        if (!readFileRange(file.handle, start, static_cast<std::size_t>(size - start), data)) {
            const DWORD error = GetLastError();
            std::string message = "The log file could not be read.";
            const std::string detail = win32ErrorMessage(error);
            if (!detail.empty()) {
                message += " " + detail;
            }
            message += " (error " + std::to_string(error) + ")";
            reportStatus(false, message);
            return;
        }

        std::size_t parseBegin = 0;
        if (start > 0) {
            const std::size_t firstNewline = data.find('\n');
            parseBegin = firstNewline == std::string::npos ? data.size() : firstNewline + 1;
        }

        const std::size_t lastNewline = data.rfind('\n');
        std::size_t parseEnd = parseBegin;
        if (lastNewline != std::string::npos && lastNewline >= parseBegin) {
            parseEnd = lastNewline + 1;
        }

        std::vector<Entry> entries;
        std::size_t position = parseBegin;
        while (position < parseEnd) {
            const std::size_t newline = data.find('\n', position);
            if (newline == std::string::npos || newline >= parseEnd) {
                break;
            }
            const std::string_view line(data.data() + position, newline - position);
            if (!line.empty() && line != "\r") {
                const ParsedLogLine parsed = parseLogLine(line);
                Entry entry;
                entry.timestamp = parsed.timestamp;
                entry.level = parsed.level;
                entry.message = parsed.message;
                entry.severity = parsed.severity;
                entries.push_back(std::move(entry));
            }
            position = newline + 1;
        }

        if (entries.size() > kMaxEntries) {
            entries.erase(entries.begin(), entries.end() - static_cast<std::ptrdiff_t>(kMaxEntries));
        }

        Update update;
        update.reset = true;
        update.entries = std::move(entries);
        update.fileAvailable = true;
        update.statusKnown = true;
        if (!postUpdate(std::move(update))) {
            return;
        }

        m_fileState.initialized = true;
        m_fileState.offset = start + parseEnd;
        m_fileState.volumeSerial = info.dwVolumeSerialNumber;
        m_fileState.fileIndexHigh = info.nFileIndexHigh;
        m_fileState.fileIndexLow = info.nFileIndexLow;
        m_fileState.header = std::move(header);
        return;
    }

    if (size <= m_fileState.offset) {
        return;
    }

    const std::size_t toRead = static_cast<std::size_t>(
        std::min<std::uint64_t>(size - m_fileState.offset, kMaxReadBytes));
    std::string data;
    if (!readFileRange(file.handle, m_fileState.offset, toRead, data)) {
        const DWORD error = GetLastError();
        std::string message = "The log file could not be read.";
        const std::string detail = win32ErrorMessage(error);
        if (!detail.empty()) {
            message += " " + detail;
        }
        message += " (error " + std::to_string(error) + ")";
        reportStatus(false, message);
        return;
    }

    if (data.empty()) {
        return;
    }

    const std::size_t lastNewline = data.rfind('\n');
    if (lastNewline == std::string::npos) {
        // A line larger than the per-poll read limit would otherwise stall the
        // monitor forever. Drop that pathological chunk and continue later.
        if (data.size() >= kMaxReadBytes) {
            m_fileState.offset += data.size();
        }
        return;
    }

    const std::size_t parseEnd = lastNewline + 1;
    std::vector<Entry> entries;
    std::size_t position = 0;
    while (position < parseEnd) {
        const std::size_t newline = data.find('\n', position);
        if (newline == std::string::npos || newline >= parseEnd) {
            break;
        }
        const std::string_view line(data.data() + position, newline - position);
        if (!line.empty() && line != "\r") {
            const ParsedLogLine parsed = parseLogLine(line);
            Entry entry;
            entry.timestamp = parsed.timestamp;
            entry.level = parsed.level;
            entry.message = parsed.message;
            entry.severity = parsed.severity;
            entries.push_back(std::move(entry));
        }
        position = newline + 1;
    }

    if (entries.size() > kMaxEntries) {
        entries.erase(entries.begin(), entries.end() - static_cast<std::ptrdiff_t>(kMaxEntries));
    }

    if (entries.empty()) {
        m_fileState.offset += parseEnd;
        return;
    }

    Update update;
    update.entries = std::move(entries);
    update.fileAvailable = true;
    update.statusKnown = true;
    if (!postUpdate(std::move(update))) {
        return;
    }

    m_fileState.offset += parseEnd;
}

bool Logs::postUpdate(Update&& update)
{
    std::lock_guard<std::mutex> lock(m_updatesMutex);
    if (m_updates.size() >= kMaxQueuedUpdates) {
        return false;
    }
    m_updates.push_back(std::move(update));
    return true;
}

void Logs::drainUpdates()
{
    std::deque<Update> updates;
    {
        std::lock_guard<std::mutex> lock(m_updatesMutex);
        updates.swap(m_updates);
    }

    for (Update& update : updates) {
        applyUpdate(std::move(update));
    }
}

void Logs::applyUpdate(Update&& update)
{
    if (update.statusKnown) {
        m_statusKnown = true;
        m_fileAvailable = update.fileAvailable;
        m_error = update.error;
    }

    const bool hasEntries = !update.entries.empty();
    if (update.reset) {
        m_entries = std::move(update.entries);
        if (m_autoScroll) {
            m_scrollToBottom = true;
        }
    } else if (hasEntries) {
        m_entries.insert(
            m_entries.end(),
            std::make_move_iterator(update.entries.begin()),
            std::make_move_iterator(update.entries.end()));
        if (m_entries.size() > kMaxEntries) {
            m_entries.erase(
                m_entries.begin(),
                m_entries.end() - static_cast<std::ptrdiff_t>(kMaxEntries));
        }
        if (m_autoScroll) {
            m_scrollToBottom = true;
        }
    }
}

void Logs::requestRefresh()
{
    m_refreshRequested.store(true);
    m_workerCv.notify_all();
}

void Logs::setPaused(bool paused)
{
    if (m_paused == paused) {
        return;
    }

    m_paused = paused;
    m_pausedWorker.store(paused);
    m_workerCv.notify_all();
    Logger::get().info(paused ? "Log viewer paused" : "Log viewer resumed");
}

void Logs::clearFilters()
{
    m_search[0] = '\0';
    m_searchLower.clear();
    for (bool& enabled : m_levels) {
        enabled = true;
    }
}

void Logs::clearView()
{
    m_entries.clear();
    m_scrollToBottom = true;
}

void Logs::scrollToLatest()
{
    m_scrollToBottom = true;
}

bool Logs::matchesFilters(const Entry& entry) const
{
    if (entry.severity >= 0 && entry.severity < 4 && !m_levels[entry.severity]) {
        return false;
    }

    if (!m_searchLower.empty()) {
        if (!containsCaseInsensitive(entry.message, m_searchLower) &&
            !containsCaseInsensitive(entry.level, m_searchLower) &&
            !containsCaseInsensitive(entry.timestamp, m_searchLower)) {
            return false;
        }
    }
    return true;
}

void Logs::render()
{
    drainUpdates();

    ImGui::SetNextWindowSize(ImVec2(0, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Logs", nullptr, ImGuiWindowFlags_None);

    ImGui::TextUnformatted("Application Logs");
    ImGui::SameLine();
    if (m_paused) {
        ImGui::TextColored(kLogWarning, "PAUSED");
    } else {
        ImGui::TextColored(kLogLive, "LIVE");
    }
    ImGui::SameLine();
    ImGui::TextDisabled("| %zu loaded", m_entries.size());
    ImGui::Separator();

    renderToolbar();

    std::vector<const Entry*> visible;
    visible.reserve(m_entries.size());
    for (const Entry& entry : m_entries) {
        if (matchesFilters(entry)) {
            visible.push_back(&entry);
        }
    }

    renderStatus(visible.size());
    renderEntries(visible);

    ImGui::End();
}

void Logs::renderToolbar()
{
    ImGui::SetNextItemWidth(250.0f);
    if (ImGui::InputTextWithHint(
            "##LogSearch",
            "Search log text...",
            m_search,
            sizeof(m_search),
            ImGuiInputTextFlags_AutoSelectAll)) {
        m_searchLower = toLowerAscii(m_search);
    }

    ImGui::SameLine();
    if (ImGui::Button("Clear Filters")) {
        clearFilters();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Clear the search text and re-enable all severity levels.");
    }

    ImGui::SameLine();
    if (ImGui::Button("Refresh")) {
        requestRefresh();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Reload the most recent part of the log file now.");
    }

    ImGui::SameLine();
    if (ImGui::Button(m_paused ? "Resume" : "Pause", ImVec2(72.0f, 0.0f))) {
        setPaused(!m_paused);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(m_paused
            ? "Resume reading new log entries."
            : "Stop reading new log entries until resumed.");
    }

    ImGui::SameLine();
    if (ImGui::Checkbox("Auto-scroll", &m_autoScroll)) {
        if (m_autoScroll) {
            scrollToLatest();
        }
    }

    ImGui::TextDisabled("Levels");
    ImGui::SameLine();
    ImGui::Checkbox("Debug", &m_levels[0]);
    ImGui::SameLine();
    ImGui::Checkbox("Info", &m_levels[1]);
    ImGui::SameLine();
    ImGui::Checkbox("Warning", &m_levels[2]);
    ImGui::SameLine();
    ImGui::Checkbox("Error", &m_levels[3]);

    ImGui::SameLine();
    if (ImGui::Button("Latest")) {
        scrollToLatest();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Scroll to the latest loaded entry.");
    }

    ImGui::SameLine();
    if (ImGui::Button("Clear View")) {
        clearView();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Remove entries from this view only. The log file is not modified.");
    }
}

void Logs::renderStatus(std::size_t visibleCount)
{
    if (!m_error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, kLogError);
        ImGui::TextWrapped("Log file unavailable: %s", m_error.c_str());
        ImGui::PopStyleColor();
        if (ImGui::Button("Retry##LogFileRetry")) {
            requestRefresh();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", m_logPath.c_str());
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", m_logPath.c_str());
        }
    } else {
        if (!m_statusKnown) {
            ImGui::TextDisabled("Connecting to the log file...");
        } else {
            ImGui::TextDisabled("File: %s", m_logPath.c_str());
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", m_logPath.c_str());
            }
        }
    }

    ImGui::TextDisabled(
        "Showing %zu of %zu entries%s",
        visibleCount,
        m_entries.size(),
        m_paused ? " - live updates paused" : "");
}

void Logs::renderEntries(const std::vector<const Entry*>& visible)
{
    if (visible.empty()) {
        ImGui::BeginChild("##LogEmpty", ImVec2(0.0f, 0.0f), true);

        const char* message = "No log entries loaded yet.";
        if (m_statusKnown && !m_fileAvailable) {
            message = "The log file is unavailable.";
        } else if (m_statusKnown && m_fileAvailable && m_entries.empty()) {
            message = "The log file is empty. New entries will appear automatically.";
        } else if (!m_entries.empty()) {
            message = "No entries match the current search or severity filters.";
        }

        const ImVec2 messageSize = ImGui::CalcTextSize(message);
        const float centerY = (ImGui::GetWindowHeight() - messageSize.y) * 0.5f;
        ImGui::SetCursorPosY(std::max(0.0f, centerY - 20.0f));
        ImGui::SetCursorPosX(std::max(0.0f, (ImGui::GetWindowWidth() - messageSize.x) * 0.5f));
        ImGui::TextDisabled("%s", message);

        if (!m_entries.empty()) {
            const float buttonWidth = 110.0f;
            ImGui::SetCursorPosX(std::max(0.0f, (ImGui::GetWindowWidth() - buttonWidth) * 0.5f));
            if (ImGui::Button("Clear Filters##EmptyState", ImVec2(buttonWidth, 0.0f))) {
                clearFilters();
            }
        }

        ImGui::EndChild();
        return;
    }

    ImGui::BeginChild("##LogScroll", ImVec2(0.0f, 0.0f), true);
    if (ImGui::BeginTable(
            "##LogTable",
            3,
            ImGuiTableFlags_RowBg |
                ImGuiTableFlags_BordersInnerH |
                ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, 175.0f);
        ImGui::TableSetupColumn("Level", ImGuiTableColumnFlags_WidthFixed, 76.0f);
        ImGui::TableSetupColumn("Message", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        const float rowHeight =
            ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2.0f;
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(visible.size()), rowHeight);
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const Entry& entry = *visible[static_cast<std::size_t>(row)];
                ImGui::TableNextRow();

                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted(entry.timestamp.c_str());

                ImGui::TableSetColumnIndex(1);
                ImGui::TextColored(levelColor(entry.severity), "%s", entry.level.c_str());

                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted(entry.message.c_str());
                if (ImGui::IsItemHovered() && entry.message.size() > 80) {
                    ImGui::SetTooltip("%.500s", entry.message.c_str());
                }
            }
        }

        ImGui::EndTable();
    }

    if (m_scrollToBottom) {
        ImGui::SetScrollY(ImGui::GetScrollMaxY());
        m_scrollToBottom = false;
    }
    ImGui::EndChild();
}

} // namespace answered
