#pragma once

// Pure hotkey validation, conflict detection and formatting.
// No application state: HotkeyManager and the tests both use these helpers.

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

namespace answered::hotkeys {

constexpr int kModifierMask = MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN;

struct Combination
{
    int virtualKey{0};
    int modifiers{0};

    bool operator==(const Combination& other) const
    {
        return virtualKey == other.virtualKey && modifiers == other.modifiers;
    }
};

inline bool isModifierKey(int virtualKey)
{
    switch (virtualKey) {
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_SHIFT:   case VK_LSHIFT:   case VK_RSHIFT:
    case VK_MENU:    case VK_LMENU:    case VK_RMENU:
    case VK_LWIN:    case VK_RWIN:
        return true;
    default:
        return false;
    }
}

// A combination needs a real key; a modifier cannot be the main key; and a
// non-function key needs at least one modifier.
inline bool isValidCombination(int virtualKey, int modifiers, std::string* error)
{
    if (virtualKey == 0) {
        if (error) *error = "No key was captured.";
        return false;
    }
    if ((modifiers & ~kModifierMask) != 0) {
        if (error) *error = "Unsupported modifier.";
        return false;
    }
    if (isModifierKey(virtualKey)) {
        if (error) *error = "A modifier cannot be used alone as the shortcut key.";
        return false;
    }
    if ((modifiers & kModifierMask) == 0 &&
        !(virtualKey >= VK_F1 && virtualKey <= VK_F24)) {
        if (error) *error = "Use at least one modifier (Ctrl, Alt, Shift or Win).";
        return false;
    }
    return true;
}

struct AssignedCombination
{
    int actionId{0};
    Combination combination;
    bool enabled{true};
};

// Returns the action id already using the combination, or 0. The action being
// rebound is passed as `ignoreActionId`.
inline int findDuplicate(const std::vector<AssignedCombination>& assigned,
                         int ignoreActionId, const Combination& candidate)
{
    for (const AssignedCombination& entry : assigned) {
        if (entry.actionId == ignoreActionId || !entry.enabled) {
            continue;
        }
        if (entry.combination == candidate) {
            return entry.actionId;
        }
    }
    return 0;
}

inline std::string keyName(int virtualKey)
{
    if (virtualKey >= 'A' && virtualKey <= 'Z') {
        return std::string(1, static_cast<char>(virtualKey));
    }
    if (virtualKey >= '0' && virtualKey <= '9') {
        return std::string(1, static_cast<char>(virtualKey));
    }
    if (virtualKey >= VK_F1 && virtualKey <= VK_F24) {
        return "F" + std::to_string(virtualKey - VK_F1 + 1);
    }
    switch (virtualKey) {
    case VK_SPACE: return "Space";
    case VK_TAB: return "Tab";
    case VK_RETURN: return "Enter";
    case VK_ESCAPE: return "Esc";
    case VK_BACK: return "Backspace";
    case VK_INSERT: return "Insert";
    case VK_DELETE: return "Delete";
    case VK_HOME: return "Home";
    case VK_END: return "End";
    case VK_PRIOR: return "PageUp";
    case VK_NEXT: return "PageDown";
    case VK_LEFT: return "Left";
    case VK_RIGHT: return "Right";
    case VK_UP: return "Up";
    case VK_DOWN: return "Down";
    case VK_OEM_1: return ";";
    case VK_OEM_PLUS: return "=";
    case VK_OEM_COMMA: return ",";
    case VK_OEM_MINUS: return "-";
    case VK_OEM_PERIOD: return ".";
    case VK_OEM_2: return "/";
    case VK_OEM_3: return "`";
    case VK_OEM_4: return "[";
    case VK_OEM_5: return "\\";
    case VK_OEM_6: return "]";
    case VK_OEM_7: return "'";
    default: break;
    }
    char buffer[32]{};
    std::snprintf(buffer, sizeof(buffer), "VK 0x%02X", virtualKey);
    return buffer;
}

inline std::string formatShortcut(int virtualKey, int modifiers)
{
    if (virtualKey == 0) {
        return "(none)";
    }
    std::string text;
    if (modifiers & MOD_CONTROL) text += "Ctrl+";
    if (modifiers & MOD_ALT)     text += "Alt+";
    if (modifiers & MOD_SHIFT)   text += "Shift+";
    if (modifiers & MOD_WIN)     text += "Win+";
    text += keyName(virtualKey);
    return text;
}

} // namespace answered::hotkeys
