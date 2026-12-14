#include "pch.h"
#include "core/ScreenInspection.h"

#include <windows.h>
#include <uiautomation.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <string>
#include <vector>

#include "core/BackgroundWindowResolver.h"
#include "core/SafeWin32.h"
#include "core/Utf8.h"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uiautomationcore.lib")

namespace answered {

namespace {

using Microsoft::WRL::ComPtr;

class ComScope
{
public:
    ComScope()
    {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        m_shouldUninitialize = SUCCEEDED(hr);
        m_usable = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
    }
    ~ComScope()
    {
        if (m_shouldUninitialize) {
            ::CoUninitialize();
        }
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
    bool usable() const { return m_usable; }

private:
    bool m_shouldUninitialize{false};
    bool m_usable{false};
};

std::string toLowerAscii(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

std::string bstrToString(BSTR value)
{
    if (value == nullptr) {
        return {};
    }
    std::wstring wide(value, ::SysStringLen(value));
    return answered::to_utf8(wide);
}

} // namespace

InspectionAccumulator::InspectionAccumulator(InspectionLimits limits)
    : m_limits(limits)
{
    if (m_limits.maxChars == 0) {
        m_limits.maxChars = 1;
    }
}

bool InspectionAccumulator::canVisit(int depth) const
{
    if (depth > m_limits.maxDepth) {
        return false;
    }
    if (m_nodes >= m_limits.maxNodes) {
        return false;
    }
    return m_text.size() < m_limits.maxChars;
}

bool InspectionAccumulator::visit(int depth)
{
    if (depth > m_limits.maxDepth || m_nodes >= m_limits.maxNodes) {
        m_truncated = true;
        return false;
    }
    ++m_nodes;
    return true;
}

bool InspectionAccumulator::appendLine(const std::string& line)
{
    if (line.empty()) {
        return false;
    }
    const size_t required = line.size() + 1;
    if (m_text.size() + required > m_limits.maxChars) {
        m_truncated = true;
        const size_t room = m_limits.maxChars - m_text.size();
        if (room > 0) {
            m_text.append(line.substr(0, room));
        }
        return false;
    }
    m_text += line;
    m_text.push_back('\n');
    return true;
}

std::string controlTypeName(int controlTypeId)
{
    switch (static_cast<CONTROLTYPEID>(controlTypeId)) {
    case UIA_ButtonControlTypeId: return "Button";
    case UIA_CalendarControlTypeId: return "Calendar";
    case UIA_CheckBoxControlTypeId: return "CheckBox";
    case UIA_ComboBoxControlTypeId: return "ComboBox";
    case UIA_EditControlTypeId: return "Edit";
    case UIA_HyperlinkControlTypeId: return "Hyperlink";
    case UIA_ImageControlTypeId: return "Image";
    case UIA_ListItemControlTypeId: return "ListItem";
    case UIA_ListControlTypeId: return "List";
    case UIA_MenuControlTypeId: return "Menu";
    case UIA_MenuBarControlTypeId: return "MenuBar";
    case UIA_MenuItemControlTypeId: return "MenuItem";
    case UIA_ProgressBarControlTypeId: return "ProgressBar";
    case UIA_RadioButtonControlTypeId: return "RadioButton";
    case UIA_ScrollBarControlTypeId: return "ScrollBar";
    case UIA_SliderControlTypeId: return "Slider";
    case UIA_SpinnerControlTypeId: return "Spinner";
    case UIA_StatusBarControlTypeId: return "StatusBar";
    case UIA_TabControlTypeId: return "Tab";
    case UIA_TabItemControlTypeId: return "TabItem";
    case UIA_TextControlTypeId: return "Text";
    case UIA_ToolBarControlTypeId: return "ToolBar";
    case UIA_ToolTipControlTypeId: return "ToolTip";
    case UIA_TreeControlTypeId: return "Tree";
    case UIA_TreeItemControlTypeId: return "TreeItem";
    case UIA_WindowControlTypeId: return "Window";
    case UIA_DocumentControlTypeId: return "Document";
    case UIA_PaneControlTypeId: return "Pane";
    case UIA_GroupControlTypeId: return "Group";
    default: return "Control";
    }
}

bool isSensitiveControlName(const std::string& controlType,
                            const std::string& name,
                            const std::string& automationId)
{
    const std::string haystack = toLowerAscii(
        controlType + " " + name + " " + automationId);
    if (haystack.find("password") != std::string::npos ||
        haystack.find("passwd") != std::string::npos ||
        haystack.find("credential") != std::string::npos) {
        return true;
    }
    // Standalone "pin" (PIN entry), but not substrings like "spinner".
    const std::string loweredName = toLowerAscii(name);
    if (loweredName == "pin" || loweredName.find("pin code") != std::string::npos ||
        loweredName.find("pin entry") != std::string::npos) {
        return true;
    }
    return false;
}

std::string formatInspectionText(const InspectionResult& result)
{
    std::string text;
    text += "[SCREEN_INSPECT_START]\n";
    text += "Application: " + result.sourceApplication + "\n";
    text += "Window title: " + result.sourceTitle + "\n";
    text += "Dimensions: " + std::to_string(result.width) + " x " +
            std::to_string(result.height) + "\n";
    text += "Timestamp: " + std::to_string(result.timestampMs) + "\n";
    text += "Nodes visited: " + std::to_string(result.nodesVisited);
    if (result.truncated) {
        text += " (truncated)";
    }
    text += "\n--- CONTENT ---\n";
    text += result.text;
    if (!text.empty() && text.back() != '\n') {
        text.push_back('\n');
    }
    text += "[SCREEN_INSPECT_END]";
    return text;
}

InspectionResult inspectWindow(HWND target, const InspectionLimits& limits)
{
    InspectionResult result;
    result.timestampMs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());

    if (!win32::isValidWindow(target)) {
        result.error = "The selected window no longer exists.";
        return result;
    }
    if (::IsIconic(target)) {
        result.error = "The selected window is minimized.";
        return result;
    }

    RECT bounds{};
    if (win32::getWindowRect(target, &bounds)) {
        result.width = bounds.right - bounds.left;
        result.height = bounds.bottom - bounds.top;
    }
    DWORD processId = 0;
    win32::getWindowThreadProcessId(target, &processId);
    result.sourceApplication = processNameForProcessId(processId);
    result.sourceTitle = answered::to_utf8(win32::getWindowText(target));

    ComScope com;
    if (!com.usable()) {
        result.error = "COM could not be initialized for inspection.";
        return result;
    }

    ComPtr<IUIAutomation> automation;
    if (FAILED(::CoCreateInstance(CLSID_CUIAutomation, nullptr,
                                  CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&automation)))) {
        result.error = "Windows UI Automation is unavailable.";
        return result;
    }
    ComPtr<IUIAutomationElement> root;
    if (FAILED(automation->ElementFromHandle(target, &root)) || !root) {
        result.error = "Could not access the selected window's UI.";
        return result;
    }
    ComPtr<IUIAutomationTreeWalker> walker;
    if (FAILED(automation->get_ControlViewWalker(&walker)) || !walker) {
        result.error = "Could not create the UI Automation tree walker.";
        return result;
    }

    // Reserve room for the structured header/footer inside the character cap.
    InspectionLimits contentLimits = limits;
    contentLimits.maxChars = limits.maxChars > 512 ? limits.maxChars - 512 : limits.maxChars;
    InspectionAccumulator accumulator(contentLimits);

    struct Frame
    {
        ComPtr<IUIAutomationElement> element;
        int depth{0};
    };
    std::vector<Frame> stack;
    stack.push_back(Frame{ root, 0 });

    const ULONGLONG start = ::GetTickCount64();
    while (!stack.empty()) {
        if (::GetTickCount64() - start >
            static_cast<ULONGLONG>(std::max(1, limits.timeoutMs))) {
            result.truncated = true;
            break;
        }
        Frame frame = std::move(stack.back());
        stack.pop_back();

        if (!accumulator.visit(frame.depth)) {
            break;
        }

        CONTROLTYPEID controlType = 0;
        frame.element->get_CurrentControlType(&controlType);
        BSTR name = nullptr;
        frame.element->get_CurrentName(&name);
        BSTR automationId = nullptr;
        frame.element->get_CurrentAutomationId(&automationId);
        BOOL isPassword = FALSE;
        frame.element->get_CurrentIsPassword(&isPassword);

        const std::string controlName = bstrToString(name);
        const std::string controlAutomationId = bstrToString(automationId);
        const std::string typeName = controlTypeName(static_cast<int>(controlType));
        ::SysFreeString(name);
        ::SysFreeString(automationId);

        if (isPassword ||
            isSensitiveControlName(typeName, controlName, controlAutomationId)) {
            accumulator.appendLine(typeName + " [sensitive control omitted]");
        } else {
            std::string line = typeName;
            if (!controlName.empty()) {
                line += " \"" + controlName + "\"";
            }
            if (controlType == UIA_EditControlTypeId ||
                controlType == UIA_DocumentControlTypeId) {
                ComPtr<IUIAutomationValuePattern> valuePattern;
                if (SUCCEEDED(frame.element->GetCurrentPatternAs(
                        UIA_ValuePatternId, IID_PPV_ARGS(&valuePattern))) &&
                    valuePattern) {
                    BSTR value = nullptr;
                    if (SUCCEEDED(valuePattern->get_CurrentValue(&value))) {
                        const std::string textValue = bstrToString(value);
                        if (!textValue.empty()) {
                            line += " = " + textValue;
                        }
                        ::SysFreeString(value);
                    }
                }
            }
            accumulator.appendLine(line);
        }

        if (!accumulator.canVisit(frame.depth + 1) ||
            stack.size() > static_cast<size_t>(limits.maxNodes) * 2u) {
            continue;
        }
        ComPtr<IUIAutomationElement> child;
        HRESULT childResult =
            walker->GetFirstChildElement(frame.element.Get(), &child);
        while (SUCCEEDED(childResult) && child) {
            stack.push_back(Frame{ child, frame.depth + 1 });
            ComPtr<IUIAutomationElement> next;
            childResult = walker->GetNextSiblingElement(child.Get(), &next);
            child = std::move(next);
        }
    }

    result.nodesVisited = accumulator.nodeCount();
    result.truncated = result.truncated || accumulator.truncated();
    result.text = accumulator.text();
    result.ok = true;
    return result;
}

} // namespace answered
