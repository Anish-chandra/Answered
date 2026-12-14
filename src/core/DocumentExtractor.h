#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/ImageData.h"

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
//
// Image attachments preserve the original binary bytes plus the sniffed MIME
// type and intrinsic dimensions. The bytes are what providers receive; the
// local path is never used as a substitute for image data.
struct ImageData
{
    std::string mimeType;
    int width{0};
    int height{0};
    std::vector<unsigned char> bytes;

    bool valid() const { return !bytes.empty() && !mimeType.empty(); }
};

struct Attachment
{
    std::string sourcePath;
    std::string fileName;
    std::string sourceLabel; // user-facing origin (app/window), never a local path
    std::string extension;
    uint64_t fileSize{0};
    std::string text;
    std::string error;
    bool isImage{false};
    ImageData image;

    bool ok() const { return error.empty(); }
};

// Stateless text extraction for the supported document types.
// Supported formats: plain text and source/config files (TXT, MD, CSV, TSV,
// JSON, XML, YAML, TOML, INI, LOG, SQL and common programming languages),
// PDF (text-based documents) and DOCX, plus PNG, JPEG, BMP and WebP images
// (preserved as binary image data, never converted to text).
// Extraction never executes content: scripts, macros, formulas and embedded
// objects are ignored.
class DocumentExtractor
{
public:
    // Lower-case extensions without the dot.
    static std::vector<std::string> supportedExtensions();
    static bool isSupportedExtension(const std::string& extension);

    // Extracts plain text from `path` (a UTF-8 path).
    // Never throws: on failure the returned Attachment has a non-empty error.
    // The limits parameter uses the global default when not specified.
    static Attachment extract(const std::string& path,
                              const ExtractionLimits& limits = {});
};

} // namespace answered

// Free function
std::vector<std::string> listSupportedExtensions();
