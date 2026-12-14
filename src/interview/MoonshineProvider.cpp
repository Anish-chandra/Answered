#include "pch.h"
#include "interview/MoonshineProvider.h"

#include <windows.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <mutex>
#include <string>
#include <vector>

#include "ai/ImagePayload.h"
#include "core/Utf8.h"

namespace answered::interview {

namespace {

std::wstring quoteArgument(const std::wstring& value)
{
    return L"\"" + value + L"\"";
}

std::string speakerKey(Speaker speaker)
{
    return speaker == Speaker::Interviewer ? "interviewer" : "you";
}

Speaker speakerFromKey(const std::string& key)
{
    return key == "interviewer" ? Speaker::Interviewer : Speaker::You;
}

} // namespace

// Owns the worker process, its pipes and the kill-on-close job object.
struct MoonshineProvider::ProcessHandle
{
    HANDLE process{nullptr};
    HANDLE stdinWrite{nullptr};
    HANDLE stdoutRead{nullptr};
    HANDLE job{nullptr};
    DWORD processId{0};

    ~ProcessHandle()
    {
        close();
    }

    void close()
    {
        if (stdinWrite != nullptr) {
            ::CloseHandle(stdinWrite);
            stdinWrite = nullptr;
        }
        if (stdoutRead != nullptr) {
            ::CloseHandle(stdoutRead);
            stdoutRead = nullptr;
        }
        if (process != nullptr) {
            ::CloseHandle(process);
            process = nullptr;
        }
        if (job != nullptr) {
            // KILL_ON_JOB_CLOSE guarantees no orphan worker.
            ::CloseHandle(job);
            job = nullptr;
        }
    }
};

MoonshineProvider::MoonshineProvider(Config config)
    : m_config(std::move(config))
{
}

MoonshineProvider::~MoonshineProvider()
{
    shutdown();
}

bool MoonshineProvider::startProcess(std::string* error)
{
    SECURITY_ATTRIBUTES attributes{};
    attributes.nLength = sizeof(attributes);
    attributes.bInheritHandle = TRUE;

    HANDLE stdinRead = nullptr;
    HANDLE stdinWrite = nullptr;
    HANDLE stdoutRead = nullptr;
    HANDLE stdoutWrite = nullptr;
    if (!::CreatePipe(&stdinRead, &stdinWrite, &attributes, 0) ||
        !::CreatePipe(&stdoutRead, &stdoutWrite, &attributes, 0)) {
        if (stdinRead) ::CloseHandle(stdinRead);
        if (stdinWrite) ::CloseHandle(stdinWrite);
        if (stdoutRead) ::CloseHandle(stdoutRead);
        if (stdoutWrite) ::CloseHandle(stdoutWrite);
        if (error) *error = "Could not create the speech worker pipes.";
        return false;
    }
    // Only the child ends are inherited.
    ::SetHandleInformation(stdinWrite, HANDLE_FLAG_INHERIT, 0);
    ::SetHandleInformation(stdoutRead, HANDLE_FLAG_INHERIT, 0);

    const std::wstring python = answered::from_utf8(m_config.pythonExecutable);
    const std::wstring script = answered::from_utf8(m_config.workerScriptPath);
    std::wstring commandLine = quoteArgument(python) + L" -u " + quoteArgument(script);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = stdinRead;
    startup.hStdOutput = stdoutWrite;
    startup.hStdError = stdoutWrite;

    PROCESS_INFORMATION processInfo{};
    const BOOL created = ::CreateProcessW(
        nullptr, commandLine.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &processInfo);

    ::CloseHandle(stdinRead);
    ::CloseHandle(stdoutWrite);

    if (!created) {
        ::CloseHandle(stdinWrite);
        ::CloseHandle(stdoutRead);
        if (error) {
            *error = "Python was not found ('" + m_config.pythonExecutable +
                "'). Install Python or set the interpreter path in Interview settings.";
        }
        return false;
    }

    m_process = std::make_unique<ProcessHandle>();
    m_process->process = processInfo.hProcess;
    m_process->processId = processInfo.dwProcessId;
    m_process->stdinWrite = stdinWrite;
    m_process->stdoutRead = stdoutRead;
    ::CloseHandle(processInfo.hThread);

    // Kill-on-close job: no orphan worker even if Answered crashes.
    HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
    if (job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        ::SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                  &limit, sizeof(limit));
        if (!::AssignProcessToJobObject(job, m_process->process)) {
            ::CloseHandle(job);
            job = nullptr;
        }
    }
    m_process->job = job;
    return true;
}

bool MoonshineProvider::writeLine(const std::string& line)
{
    std::lock_guard<std::mutex> lock(m_writeMutex);
    if (!m_process || m_process->stdinWrite == nullptr) {
        return false;
    }
    const std::string data = line + "\n";
    DWORD written = 0;
    const BOOL ok = ::WriteFile(m_process->stdinWrite, data.data(),
                               static_cast<DWORD>(data.size()), &written, nullptr);
    return ok != FALSE && written == data.size();
}

void MoonshineProvider::pushChunk(const TranscriptChunk& chunk)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_chunks.push_back(chunk);
}

void MoonshineProvider::readerLoop()
{
    std::string pending;
    char buffer[4096];
    bool sawEof = false;

    while (!m_readerStop.load() || !sawEof) {
        if (m_process == nullptr || m_process->stdoutRead == nullptr) {
            break;
        }
        DWORD read = 0;
        const BOOL ok = ::ReadFile(m_process->stdoutRead, buffer, sizeof(buffer),
                                   &read, nullptr);
        if (!ok || read == 0) {
            sawEof = true;
            break;
        }
        pending.append(buffer, read);
        size_t newline = 0;
        while ((newline = pending.find('\n')) != std::string::npos) {
            const std::string line = pending.substr(0, newline);
            pending.erase(0, newline + 1);
            if (line.empty()) {
                continue;
            }
            nlohmann::json message;
            try {
                message = nlohmann::json::parse(line);
            } catch (...) {
                continue; // non-JSON worker output is ignored
            }
            const std::string type = message.value("type", std::string());
            if (type == "ready") {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_ready = true;
                m_statusMessage = "Moonshine worker ready.";
                m_readyCv.notify_all();
            } else if (type == "error") {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_readyError = message.value("message", std::string("Speech worker error."));
                m_failed = true;
                m_readyCv.notify_all();
            } else if (type == "partial" || type == "final") {
                TranscriptChunk chunk;
                chunk.speaker = speakerFromKey(message.value("speaker", std::string("you")));
                chunk.text = message.value("text", std::string());
                chunk.isFinal = (type == "final");
                if (!chunk.text.empty()) {
                    pushChunk(chunk);
                }
            }
        }
    }

    // EOF without an explicit shutdown means the worker died.
    if (!m_readerStop.load()) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_failed = true;
        if (m_readyError.empty()) {
            m_readyError = "The speech worker exited unexpectedly.";
        }
        m_statusMessage = m_readyError;
        m_readyCv.notify_all();
    }
    m_available.store(false);
}

bool MoonshineProvider::handshake(std::string* error)
{
    nlohmann::json hello;
    hello["type"] = "hello";
    hello["modelPath"] = m_config.modelPath;
    if (!writeLine(hello.dump())) {
        if (error) *error = "Could not send the startup message to the speech worker.";
        return false;
    }
    std::unique_lock<std::mutex> lock(m_mutex);
    const bool signaled = m_readyCv.wait_for(lock, std::chrono::seconds(15),
                                             [this] { return m_ready || m_failed; });
    if (!signaled) {
        if (error) *error = "The speech worker did not respond in time.";
        return false;
    }
    if (!m_ready) {
        if (error) *error = m_readyError.empty() ? "The speech worker failed."
                                                 : m_readyError;
        return false;
    }
    return true;
}

bool MoonshineProvider::initialize(std::string* error)
{
    shutdown();

    if (m_config.workerScriptPath.empty() ||
        ::GetFileAttributesW(answered::from_utf8(m_config.workerScriptPath).c_str()) ==
            INVALID_FILE_ATTRIBUTES) {
        if (error) {
            *error = "The Moonshine worker script was not found. "
                     "Expected tools/moonshine_worker.py next to the application.";
        }
        m_statusMessage = error ? *error : "Worker script missing.";
        return false;
    }
    if (m_config.modelPath.empty() ||
        ::GetFileAttributesW(answered::from_utf8(m_config.modelPath).c_str()) ==
            INVALID_FILE_ATTRIBUTES) {
        if (error) {
            *error = "The Moonshine model is not configured. Install it with "
                     "'pip install moonshine-voice' and download a model, then set "
                     "the model path in Interview settings. Nothing is downloaded automatically.";
        }
        m_statusMessage = error ? *error : "Model missing.";
        return false;
    }

    std::string startError;
    if (!startProcess(&startError)) {
        if (error) *error = startError;
        m_statusMessage = startError;
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_ready = false;
        m_failed = false;
        m_readyError.clear();
    }
    m_readerStop.store(false);
    try {
        m_reader = std::thread(&MoonshineProvider::readerLoop, this);
    } catch (...) {
        if (error) *error = "Could not start the speech worker reader thread.";
        return false;
    }

    if (!handshake(error)) {
        shutdown();
        return false;
    }
    m_available.store(true);
    return true;
}

bool MoonshineProvider::available() const
{
    return m_available.load() && m_process != nullptr;
}

SttStatus MoonshineProvider::status() const
{
    SttStatus status;
    status.engineId = "moonshine";
    status.engineName = "Moonshine (local)";
    status.local = true;
    status.available = available();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        status.message = m_statusMessage.empty()
            ? (status.available ? "Ready" : "Not initialized")
            : m_statusMessage;
    }
    return status;
}

void MoonshineProvider::feedAudio(Speaker speaker, const int16_t* samples, size_t count)
{
    if (!available() || samples == nullptr || count == 0) {
        return;
    }
    nlohmann::json message;
    message["type"] = "audio";
    message["speaker"] = speakerKey(speaker);
    message["pcm16"] = ai::base64Encode(
        reinterpret_cast<const unsigned char*>(samples), count * sizeof(int16_t));
    writeLine(message.dump());
}

void MoonshineProvider::poll(std::vector<TranscriptChunk>* out)
{
    if (out == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    while (!m_chunks.empty()) {
        out->push_back(std::move(m_chunks.front()));
        m_chunks.pop_front();
    }
}

void MoonshineProvider::reset()
{
    writeLine("{\"type\":\"reset\"}");
    std::lock_guard<std::mutex> lock(m_mutex);
    m_chunks.clear();
}

void MoonshineProvider::shutdown()
{
    m_readerStop.store(true);
    if (m_process) {
        writeLine("{\"type\":\"shutdown\"}");
        {
            std::lock_guard<std::mutex> lock(m_writeMutex);
            if (m_process->stdinWrite != nullptr) {
                ::CloseHandle(m_process->stdinWrite);
                m_process->stdinWrite = nullptr;
            }
        }
        if (m_process->process != nullptr) {
            if (::WaitForSingleObject(m_process->process, 2000) == WAIT_TIMEOUT) {
                ::TerminateProcess(m_process->process, 1);
                ::WaitForSingleObject(m_process->process, 1000);
            }
        }
    }
    if (m_reader.joinable()) {
        m_reader.join();
    }
    {
        // The audio threads are joined by the owner before shutdown, but keep
        // the handle swap under the same lock used by writeLine().
        std::lock_guard<std::mutex> lock(m_writeMutex);
        m_process.reset(); // closes the job object -> guarantees no orphan
    }
    m_available.store(false);
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_chunks.clear();
        m_ready = false;
        m_failed = false;
    }
}

} // namespace answered::interview
