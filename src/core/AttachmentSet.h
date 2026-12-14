#pragma once

#include "core/DocumentExtractor.h"
#include <string>
#include <vector>

namespace answered {

// Ordered attachment collection with duplicate prevention and aggregate
// limits. Owned by the Assistant UI; all methods run on the UI thread.
class AttachmentSet
{
public:
    explicit AttachmentSet(ExtractionLimits limits = {});

    // Adds and extracts one file.
    // Returns true on success. A file whose extraction fails is still stored
    // (with its error) so the user can see why; duplicates, the attachment
    // count limit and the total text limit are rejected without storing.
    bool add(const std::string& path, std::string* error = nullptr);

    // One attachment that already lives in memory (captured screenshot or
    // Screen Inspect text). No file is written or read.
    struct InMemoryAttachment
    {
        std::string fileName;
        std::string sourceLabel;
        std::string text;    // text attachments
        ImageData image;     // image attachments
        bool isImage{false};
    };
    bool addInMemory(const InMemoryAttachment& attachment,
                     std::string* error = nullptr);

    bool remove(size_t index);
    void clear();

    size_t size() const { return m_items.size(); }
    bool empty() const { return m_items.empty(); }
    const std::vector<Attachment>& items() const { return m_items; }

    size_t totalTextChars() const;

    // Image attachments only (binary data travels as provider image inputs).
    std::vector<const Attachment*> imageItems() const;

    // Delimited provider context for the attached documents ("" if none).
    // Document text is treated as untrusted data and delimiter collisions are
    // neutralized.
    std::string buildContext() const;

    // Compact one-line metadata summary for persisted history ("" if none).
    // Contains file names and sizes only - never document content.
    std::string metadataSummary() const;

private:
    ExtractionLimits m_limits;
    std::vector<Attachment> m_items;
};

} // namespace answered

// Free function
std::vector<std::string> listSupportedExtensions();
