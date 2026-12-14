#include "AttachmentSet.h"
#include "DocumentExtractor.h"
#include <algorithm>
#include <iterator>
#include <utility>

namespace answered {

// ----------------------------------------------------------------------------
// AttachmentSet constructors
// ----------------------------------------------------------------------------

AttachmentSet::AttachmentSet(ExtractionLimits limits)
    : m_limits(limits)
{}

// ----------------------------------------------------------------------------
// add — try to add and extract one file; returns true on success
// ----------------------------------------------------------------------------

bool AttachmentSet::add(const std::string& path, std::string* error)
{
    // Prevent duplicates by sourcePath
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (m_items[i].sourcePath == path) {
            if (error) *error = "Duplicate attachment: " + path;
            return false;
        }
    }

    // Enforce max attachments count
    if (m_items.size() >= m_limits.maxAttachments) {
        if (error) *error = "Too many attachments: maximum " +
            std::to_string(m_limits.maxAttachments) + " allowed";
        return false;
    }

    // Extract via DocumentExtractor
    Attachment extracted = DocumentExtractor::extract(path, m_limits);

    if (!extracted.ok()) {
        // Store the failed attachment so the user can see the error
        m_items.push_back(extracted);
        if (error) *error = "Extraction failed: " + extracted.error;
        return true; // still "success" from the UI perspective — error is visible
    }

    // Enforce total text limit
    if (totalTextChars() > 400u * 1024u) {
        // Remove the last one we just added and reject
        m_items.pop_back();
        if (error) *error = "Total extracted text exceeds limit of 400k characters";
        return false;
    }

    // Store the successfully extracted attachment
    m_items.push_back(std::move(extracted));
    if (error) *error = "";
    return true;
}

// ----------------------------------------------------------------------------
// addInMemory - store a capture/inspection attachment without any file I/O
// ----------------------------------------------------------------------------

bool AttachmentSet::addInMemory(const InMemoryAttachment& attachment,
                                std::string* error)
{
    if (m_items.size() >= m_limits.maxAttachments) {
        if (error) *error = "Too many attachments: maximum " +
            std::to_string(m_limits.maxAttachments) + " allowed";
        return false;
    }

    Attachment item;
    item.fileName = attachment.fileName.empty()
        ? (attachment.isImage ? std::string("capture.png") : std::string("inspect.txt"))
        : attachment.fileName;
    item.sourceLabel = attachment.sourceLabel;

    if (attachment.isImage) {
        if (!attachment.image.valid()) {
            if (error) *error = "The image data is empty or invalid.";
            return false;
        }
        if (attachment.image.bytes.size() > m_limits.maxFileBytes) {
            if (error) *error = "The image is too large for an attachment.";
            return false;
        }
        item.isImage = true;
        item.image = attachment.image;
        item.fileSize = attachment.image.bytes.size();
        if (attachment.image.mimeType == "image/png") item.extension = "png";
        else if (attachment.image.mimeType == "image/jpeg") item.extension = "jpg";
        else if (attachment.image.mimeType == "image/bmp") item.extension = "bmp";
        else if (attachment.image.mimeType == "image/webp") item.extension = "webp";
    } else {
        if (attachment.text.empty()) {
            if (error) *error = "The inspection text is empty.";
            return false;
        }
        if (totalTextChars() + attachment.text.size() > m_limits.maxTotalTextChars) {
            if (error) *error = "The attachment text exceeds the total limit.";
            return false;
        }
        item.text = attachment.text;
        item.fileSize = attachment.text.size();
        item.extension = "txt";
    }

    // Duplicate prevention: same name and same payload size.
    for (const Attachment& existing : m_items) {
        if (existing.fileName == item.fileName &&
            existing.fileSize == item.fileSize) {
            if (error) *error = "Duplicate attachment: " + item.fileName;
            return false;
        }
    }

    m_items.push_back(std::move(item));
    if (error) error->clear();
    return true;
}

// ----------------------------------------------------------------------------
// remove - remove item at index; returns true on success
// ----------------------------------------------------------------------------

bool AttachmentSet::remove(size_t index)
{
    if (index < m_items.size()) {
        m_items.erase(m_items.begin() + static_cast<ptrdiff_t>(index));
        return true;
    }
    return false;
}

// ----------------------------------------------------------------------------
// clear — remove all items
// ----------------------------------------------------------------------------

void AttachmentSet::clear()
{
    m_items.clear();
}

// ----------------------------------------------------------------------------
// totalTextChars — sum of all extracted text lengths
// ----------------------------------------------------------------------------

size_t AttachmentSet::totalTextChars() const
{
    size_t total = 0;
    for (const auto& item : m_items) {
        if (!item.error.empty()) continue; // count only successful extractions
        total += item.text.size();
    }
    return total;
}

// ----------------------------------------------------------------------------
// imageItems — the image attachments, in insertion order
// ----------------------------------------------------------------------------

std::vector<const Attachment*> AttachmentSet::imageItems() const
{
    std::vector<const Attachment*> images;
    for (const auto& item : m_items) {
        if (item.isImage && item.ok()) {
            images.push_back(&item);
        }
    }
    return images;
}

// ----------------------------------------------------------------------------
// buildContext — delimited provider context for attached documents
// ----------------------------------------------------------------------------

std::string AttachmentSet::buildContext() const
{
    std::string result;
    for (size_t i = 0; i < m_items.size(); ++i) {
        const auto& item = m_items[i];
        // Images are transmitted as binary image inputs, never as text
        // context. Failed image extractions are surfaced in the UI instead.
        if (item.isImage) continue;
        if (item.ok()) {
            // Format: DOC_START\n<text>\nDOC_END
            std::string ctx = "DOC_START\n";
            ctx += item.text;
            ctx += "\nDOC_END";
            if (i == 0 && result.find("DOC_START") != std::string::npos) {
                ctx = " " + ctx;
            }
            if (!result.empty()) result += '\n';
            result += ctx;
        } else {
            std::string ctx = "DOC_START\n[extraction error: " + item.error + "]\nDOC_END";
            if (!result.empty()) result += '\n';
            result += ctx;
        }
    }
    return result;
}

// ----------------------------------------------------------------------------
// metadataSummary — compact one-line summary for persisted history
// ----------------------------------------------------------------------------

std::string AttachmentSet::metadataSummary() const
{
    if (m_items.empty()) return std::string();

    std::string result;
    for (size_t i = 0; i < m_items.size(); ++i) {
        const auto& item = m_items[i];
        if (!item.fileName.empty()) {
            if (!result.empty()) result += "; ";
            result += item.fileName;
            if (item.isImage) {
                result += "(" + std::to_string(item.image.width) + "x" +
                          std::to_string(item.image.height) + ", " +
                          std::to_string(item.fileSize) + ")";
            } else {
                result += "(" + std::to_string(item.fileSize) + ")";
            }
        }
    }
    return result;
}

// ----------------------------------------------------------------------------
// Free function: list supported extensions
// ----------------------------------------------------------------------------

std::vector<std::string> listSupportedExtensions()
{
    return DocumentExtractor::supportedExtensions();
}

} // namespace answered