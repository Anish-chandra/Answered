#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace answered {

// Limits applied while reading and extracting attached documents.
struct ExtractionLimits
{
    // Hard cap on the bytes read from one file.
    uint64_t maxFileBytes{5ull * 1024ull * 1024ull}; // 5 MiB
    // Hard cap on the extracted text of one file.
    size_t maxTextChars{200u * 1024u}; // 200k characters
    // Hard cap on the combined extracted text of one attachment set.
    size_t maxTotalTextChars{400u * 1024u}; // 400k characters
    // Hard cap on the number of attachments in one set.
    size_t maxAttachments{8};
};

// One attached document. `sourcePath` is local-only: it must never be written
// to a provider request, a conversation, an export or a log.
struct Attachment
{
    std::string sourcePath;
    std::string fileName;
    std::string extension;
    uint64_t fileSize{0};
    std::string text;
    std::string error;

    bool ok() const { return error.empty(); }
} // namespace answered
