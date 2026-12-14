#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace answered {

// Hard limits for one inspection. The traversal is bounded by depth, node
// count, extracted characters and wall-clock time, so a hostile or enormous
// UI tree can never stall the worker or exhaust memory.
struct InspectionLimits
{
    int maxDepth{8};
    int maxNodes{300};
    size_t maxChars{12000};
    int timeoutMs{2000};
};

struct InspectionResult
{
    bool ok{false};
    std::string error;
    std::string text; // bounded extracted content
    std::string sourceApplication;
    std::string sourceTitle;
    int width{0};
    int height{0};
    uint64_t timestampMs{0};
    int nodesVisited{0};
    bool truncated{false};
};

// Pure bounded accumulator (testable without UIAutomation).
class InspectionAccumulator
{
public:
    explicit InspectionAccumulator(InspectionLimits limits = {});

    bool canVisit(int depth) const;
    bool visit(int depth); // false when the depth/node limit is reached
    bool appendLine(const std::string& line);

    const std::string& text() const { return m_text; }
    int nodeCount() const { return m_nodes; }
    bool truncated() const { return m_truncated; }

private:
    InspectionLimits m_limits;
    int m_nodes{0};
    bool m_truncated{false};
    std::string m_text;
};

// Human-readable name for a UIA control type id ("Edit", "Button", ...).
std::string controlTypeName(int controlTypeId);

// Pure: true for controls whose value must never be read (password fields,
// PIN entry, credential boxes).
bool isSensitiveControlName(const std::string& controlType,
                            const std::string& name,
                            const std::string& automationId);

// Pure: builds the delimited attachment text from a result.
std::string formatInspectionText(const InspectionResult& result);

// Runs a bounded UIAutomation traversal of the selected window.
// Must not touch ImGui. Safe to run on a worker thread (COM is initialized
// per call and balanced).
InspectionResult inspectWindow(HWND target, const InspectionLimits& limits = {});

} // namespace answered
