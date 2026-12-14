#pragma once

#include <functional>
#include <string>

namespace answered::ui {

// Callback used by the renderer when the user presses a "Copy" button.
using MarkdownCopyHandler = std::function<void(const std::string&)>;

// Renders the supported Markdown subset used by Assistant messages.
//
// Supported:
//   - Paragraphs and soft line wrapping (single newlines join a paragraph).
//   - Headings: #, ##, ### (rendered at larger font scales).
//   - Bullet lists: "- item" or "* item".
//   - Numbered lists: "1. item".
//   - Inline code: `code` (distinct colour; the default ImGui font is
//     monospaced).
//   - Fenced code blocks: ```lang ... ``` with a Copy button.
//   - Emphasis: **strong** and *light* (rendered with colour, because the
//     build loads only the default ImGui font; no bold/italic face exists).
//   - Horizontal rules: --- or ***.
//
// Not supported (rendered as literal text):
//   - Tables, images, links, blockquotes, nested lists, HTML, footnotes.
//   - Hard line breaks via two trailing spaces.
//   - Full CommonMark compliance.
void renderMarkdown(const std::string& text, const MarkdownCopyHandler& onCopy);

} // namespace answered::ui
