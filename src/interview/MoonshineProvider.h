#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "interview/SpeechToTextProvider.h"

namespace answered::interview {

// Local Moonshine speech-to-text through a managed Python worker process.
//
// Protocol (JSON lines over the worker's stdin/stdout), documented in
// docs/moonshine_worker_protocol.md:
//   -> {"type":"hello","modelPath":"..."}
//   <- {"type":"ready","engine":"moonshine"} | {"type":"error","message":"..."}
//   -> {"type":"audio","speaker":"interviewer|you","pcm16":"<base64>"}
//   <- {"type":"partial","speaker":...,"text":...}
//   <- {"type":"final","speaker":...,"text":...}
//   -> {"type":"reset"} / {"type":"shutdown"}
//
// If Python, the script, the package or the model is missing, initialize()
// fails with a clear message and available() stays false. Nothing is
// installed or downloaded automatically, and audio is never sent to a cloud
// service.
class MoonshineProvider : public SpeechToTextProvider
{
public:
    struct Config
    {
        std::string pythonExecutable{"python"};
        std::string workerScriptPath; // resolved by the caller from the app dir
        std::string modelPath;       // empty = worker uses the package cache
    };

    explicit MoonshineProvider(Config config = {});
    ~MoonshineProvider() override;

    MoonshineProvider(const MoonshineProvider&) = delete;
    MoonshineProvider& operator=(const MoonshineProvider&) = delete;

    const char* id() const override { return "moonshine"; }
    const char* displayName() const override { return "Moonshine (local)"; }
    bool isLocal() const override { return true; }

    bool initialize(std::string* error) override;
    bool available() const override;
    SttStatus status() const override;

    void feedAudio(Speaker speaker, const int16_t* samples, size_t count) override;
    void poll(std::vector<TranscriptChunk>* out) override;
    void reset() override;
    void shutdown() override;

private:
    struct ProcessHandle;
    bool startProcess(std::string* error);
    bool handshake(std::string* error);
    bool writeLine(const std::string& line);
    void readerLoop();
    void pushChunk(const TranscriptChunk& chunk);

    Config m_config;
    std::unique_ptr<ProcessHandle> m_process;

    mutable std::mutex m_mutex;
    std::condition_variable m_readyCv;
    std::deque<TranscriptChunk> m_chunks;
    std::string m_readyError;
    bool m_ready{false};
    bool m_failed{false};

    std::thread m_reader;
    std::atomic<bool> m_readerStop{false};
    std::atomic<bool> m_available{false};
    std::mutex m_writeMutex;

    std::string m_statusMessage;
};

} // namespace answered::interview
