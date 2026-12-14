#include "pch.h"
#include "ui/MarkdownRenderer.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

#include "ui/Theme.h"

namespace answered::ui {

namespace {

enum class InlineStyle {
    Normal,
    Code,
    Strong,
    Light
};

struct InlineRun {
    InlineStyle style{InlineStyle::Normal};
    std::string text;
};

struct InlineToken {
    InlineStyle style{InlineStyle::Normal};
    std::string text;
};

// Theme-aware colours: the Markdown renderer runs in both windows and must
// stay readable in the dark and light themes.
ImVec4 inlineCodeColor()
{
    return ui::isLightTheme() ? ImVec4(0.60f, 0.38f, 0.00f, 1.0f)
                              : ImVec4(0.96f, 0.78f, 0.52f, 1.0f);
}
ImVec4 emphasisColor()
{
    return ui::isLightTheme() ? ImVec4(0.05f, 0.45f, 0.38f, 1.0f)
                              : ImVec4(0.55f, 0.88f, 0.80f, 1.0f);
}
ImVec4 lightEmphasisColor()
{
    return ui::isLightTheme() ? ImVec4(0.38f, 0.38f, 0.44f, 1.0f)
                              : ImVec4(0.72f, 0.72f, 0.78f, 1.0f);
}
ImVec4 codeBlockBg()
{
    return ui::isLightTheme() ? ImVec4(0.90f, 0.90f, 0.92f, 1.0f)
                              : ImVec4(0.055f, 0.06f, 0.07f, 1.0f);
}
ImVec4 codeBlockBorder()
{
    return ui::isLightTheme() ? ImVec4(0.72f, 0.72f, 0.76f, 1.0f)
                              : ImVec4(0.20f, 0.22f, 0.26f, 1.0f);
}

bool startsWith(const std::string& value, const char* prefix)
{
    return value.rfind(prefix, 0) == 0;
}

std::string trimLeft(const std::string& value)
{
    size_t start = 0;
    while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) {
        ++start;
    }
    return value.substr(start);
}

std::string trimRight(const std::string& value)
{
    size_t end = value.size();
    while (end > 0 && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return value.substr(0, end);
}

std::string trim(const std::string& value)
{
    return trimRight(trimLeft(value));
}

std::vector<std::string> splitLines(const std::string& value)
{
    std::vector<std::string> lines;
    std::string current;
    for (char ch : value) {
        if (ch == '\n') {
            if (!current.empty() && current.back() == '\r') {
                current.pop_back();
            }
            lines.push_back(current);
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    if (!current.empty()) {
        if (current.back() == '\r') {
            current.pop_back();
        }
        lines.push_back(current);
    }
    return lines;
}

std::string joinLines(const std::vector<std::string>& lines)
{
    std::string result;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) {
            result += '\n';
        }
        result += lines[i];
    }
    return result;
}

// Minimal inline parser for `code`, **strong** and *light* spans.
std::vector<InlineRun> parseInline(const std::string& value)
{
    std::vector<InlineRun> runs;
    std::string normal;

    auto flushNormal = [&]() {
        if (!normal.empty()) {
            runs.push_back({InlineStyle::Normal, normal});
            normal.clear();
        }
    };

    size_t i = 0;
    while (i < value.size()) {
        if (value[i] == '`') {
            const size_t end = value.find('`', i + 1);
            if (end != std::string::npos) {
                flushNormal();
                runs.push_back({InlineStyle::Code, value.substr(i + 1, end - i - 1)});
                i = end + 1;
                continue;
            }
        } else if (value[i] == '*' && i + 1 < value.size() && value[i + 1] == '*') {
            const size_t end = value.find("**", i + 2);
            if (end != std::string::npos && end > i + 2) {
                flushNormal();
                runs.push_back({InlineStyle::Strong, value.substr(i + 2, end - i - 2)});
                i = end + 2;
                continue;
            }
        } else if (value[i] == '*') {
            const size_t end = value.find('*', i + 1);
            if (end != std::string::npos && end > i + 1) {
                flushNormal();
                runs.push_back({InlineStyle::Light, value.substr(i + 1, end - i - 1)});
                i = end + 1;
                continue;
            }
        }
        normal.push_back(value[i]);
        ++i;
    }
    flushNormal();
    return runs;
}

std::vector<InlineToken> tokenize(const std::vector<InlineRun>& runs)
{
    std::vector<InlineToken> tokens;
    for (const InlineRun& run : runs) {
        size_t i = 0;
        while (i < run.text.size()) {
            if (std::isspace(static_cast<unsigned char>(run.text[i]))) {
                ++i;
                continue;
            }
            size_t end = i;
            while (end < run.text.size() && !std::isspace(static_cast<unsigned char>(run.text[end]))) {
                ++end;
            }
            std::string word = run.text.substr(i, end - i);
            // Keep a single trailing space with the word so word wrapping
            // preserves normal inter-word spacing.
            if (end < run.text.size()) {
                word.push_back(' ');
                ++end;
            }
            tokens.push_back({run.style, std::move(word)});
            i = end;
        }
    }
    return tokens;
}

void renderInline(const std::string& value)
{
    const std::vector<InlineRun> runs = parseInline(value);
    const std::vector<InlineToken> tokens = tokenize(runs);
    if (tokens.empty()) {
        return;
    }

    const float available = ImGui::GetContentRegionAvail().x;
    float lineWidth = 0.0f;
    bool lineHasContent = false;

    for (const InlineToken& token : tokens) {
        const float tokenWidth = ImGui::CalcTextSize(token.text.c_str()).x;
        const bool wrap = lineHasContent && (lineWidth + tokenWidth > available);
        if (wrap) {
            lineHasContent = false;
            lineWidth = 0.0f;
        }

        if (lineHasContent) {
            ImGui::SameLine(0.0f, 0.0f);
        }

        switch (token.style) {
        case InlineStyle::Code:
            ImGui::TextColored(inlineCodeColor(), "%s", token.text.c_str());
            break;
        case InlineStyle::Strong:
            ImGui::TextColored(emphasisColor(), "%s", token.text.c_str());
            break;
        case InlineStyle::Light:
            ImGui::TextColored(lightEmphasisColor(), "%s", token.text.c_str());
            break;
        case InlineStyle::Normal:
        default:
            ImGui::TextUnformatted(token.text.c_str());
            break;
        }

        lineWidth += tokenWidth;
        lineHasContent = true;
    }
}

void renderHeading(const std::string& text, int level)
{
    const float scale = (level <= 1) ? 1.45f : (level == 2 ? 1.28f : 1.12f);
    ImGui::SetWindowFontScale(scale);
    ImGui::TextColored(ui::accentText(), "%s", text.c_str());
    ImGui::SetWindowFontScale(1.0f);
    ImGui::Spacing();
}

void renderListItem(const std::string& text, const std::string& marker)
{
    const float indent = (marker.size() > 2) ? 22.0f : 16.0f;
    ImGui::Indent(indent);
    ImGui::TextColored(ui::mutedText(), "%s", marker.c_str());
    ImGui::SameLine(0.0f, 6.0f);
    renderInline(text);
    ImGui::Unindent(indent);
}

void renderCodeBlock(const std::vector<std::string>& lines,
                     const std::string& language,
                     const MarkdownCopyHandler& onCopy,
                     int blockId)
{
    ImGui::PushID(blockId);

    const float lineHeight = ImGui::GetTextLineHeight();
    const float headerHeight = ImGui::GetFrameHeightWithSpacing();
    const float contentHeight = lineHeight * static_cast<float>(std::max<size_t>(lines.size(), 1));
    const float padding = ImGui::GetStyle().WindowPadding.y * 2.0f;
    const float maxHeight = 280.0f;
    const float height = std::min(maxHeight, contentHeight + headerHeight + padding);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, codeBlockBg());
    ImGui::PushStyleColor(ImGuiCol_Border, codeBlockBorder());
    ImGui::BeginChild("##code", ImVec2(0.0f, height), ImGuiChildFlags_Borders,
        ImGuiWindowFlags_HorizontalScrollbar);

    ImGui::TextDisabled("%s", language.empty() ? "code" : language.c_str());

    const std::string code = joinLines(lines);
    if (onCopy) {
        const float buttonWidth = ImGui::CalcTextSize("Copy").x +
            ImGui::GetStyle().FramePadding.x * 2.0f;
        const float buttonX = ImGui::GetWindowWidth() - buttonWidth -
            ImGui::GetStyle().WindowPadding.x;
        ImGui::SameLine(std::max(buttonX, 0.0f));
        if (ImGui::SmallButton("Copy")) {
            onCopy(code);
        }
    }

    ImGui::Separator();
    for (const std::string& line : lines) {
        ImGui::TextUnformatted(line.empty() ? " " : line.c_str());
    }

    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    ImGui::PopID();
}

int headingLevel(const std::string& line, std::string& headingText)
{
    int level = 0;
    while (level < 6 && level < static_cast<int>(line.size()) && line[level] == '#') {
        ++level;
    }
    if (level > 0 && level < static_cast<int>(line.size()) && line[level] == ' ') {
        headingText = trim(line.substr(level + 1));
        return std::min(level, 3);
    }
    return 0;
}

bool numberedItem(const std::string& text, std::string& marker, std::string& body)
{
    size_t digitEnd = 0;
    while (digitEnd < text.size() && std::isdigit(static_cast<unsigned char>(text[digitEnd]))) {
        ++digitEnd;
    }
    if (digitEnd > 0 && digitEnd + 1 < text.size() &&
        text[digitEnd] == '.' && text[digitEnd + 1] == ' ') {
        marker = text.substr(0, digitEnd + 1);
        body = text.substr(digitEnd + 2);
        return true;
    }
    return false;
}

bool isBlockStart(const std::string& line)
{
    const std::string text = trim(line);
    if (text.empty()) {
        return true;
    }
    if (startsWith(text, "```")) {
        return true;
    }
    std::string heading;
    if (headingLevel(text, heading) > 0) {
        return true;
    }
    if (text == "---" || text == "***") {
        return true;
    }
    if (startsWith(text, "- ") || startsWith(text, "* ")) {
        return true;
    }
    std::string marker;
    std::string body;
    return numberedItem(text, marker, body);
}

} // namespace

void renderMarkdown(const std::string& text, const MarkdownCopyHandler& onCopy)
{
    const std::vector<std::string> lines = splitLines(text);
    if (lines.empty()) {
        return;
    }

    int codeBlockId = 0;
    size_t i = 0;
    while (i < lines.size()) {
        const std::string raw = lines[i];
        const std::string line = trim(raw);

        if (line.empty()) {
            ++i;
            continue;
        }

        if (startsWith(line, "```")) {
            const std::string language = trim(line.substr(3));
            std::vector<std::string> code;
            ++i;
            while (i < lines.size() && !startsWith(trim(lines[i]), "```")) {
                code.push_back(lines[i]);
                ++i;
            }
            if (i < lines.size()) {
                ++i; // closing fence
            }
            renderCodeBlock(code, language, onCopy, codeBlockId++);
            ImGui::Spacing();
            continue;
        }

        std::string headingText;
        const int level = headingLevel(line, headingText);
        if (level > 0) {
            renderHeading(headingText, level);
            ++i;
            continue;
        }

        if (line == "---" || line == "***") {
            ImGui::Separator();
            ImGui::Spacing();
            ++i;
            continue;
        }

        if (startsWith(line, "- ") || startsWith(line, "* ")) {
            renderListItem(line.substr(2), "\xE2\x80\xA2"); // UTF-8 bullet
            ++i;
            continue;
        }

        std::string marker;
        std::string body;
        if (numberedItem(line, marker, body)) {
            renderListItem(body, marker);
            ++i;
            continue;
        }

        // Paragraph: join consecutive plain lines until a blank line or a
        // recognised block starts.
        std::string paragraph = line;
        size_t next = i + 1;
        while (next < lines.size()) {
            const std::string candidate = trim(lines[next]);
            if (candidate.empty() || isBlockStart(lines[next])) {
                break;
            }
            paragraph += " ";
            paragraph += candidate;
            ++next;
        }
        renderInline(paragraph);
        ImGui::Spacing();
        i = (next > i) ? next : (i + 1);
    }
}

} // namespace answered::ui
