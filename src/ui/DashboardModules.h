#pragma once

// Consolidated module navigation data.
//
// The eight feature areas removed from the Dashboard overview are still
// first-class application modules. AppShell maps these ids to its Section enum
// with an exhaustive switch, so a module can never silently disappear.

#include <cstddef>

namespace answered {

enum class DashboardModuleId
{
    SystemInfo,
    Platforms,
    Compatibility,
    Processes,
    Windows,
    Network,
    Authentication,
    Logs
};

struct DashboardModuleEntry
{
    DashboardModuleId id;
    const char* name;
    const char* description;
};

inline const DashboardModuleEntry* dashboardModuleEntries(size_t* count)
{
    static const DashboardModuleEntry entries[] = {
        { DashboardModuleId::SystemInfo,
          "System Info", "Windows version, CPU, memory, GPU and display" },
        { DashboardModuleId::Platforms,
          "Platforms", "Searchable local platform database" },
        { DashboardModuleId::Compatibility,
          "Compatibility", "Rule-based platform compatibility checks" },
        { DashboardModuleId::Processes,
          "Processes", "Running process list with paths" },
        { DashboardModuleId::Windows,
          "Windows", "Top-level window enumeration" },
        { DashboardModuleId::Network,
          "Network", "Adapters, addresses and gateways" },
        { DashboardModuleId::Authentication,
          "Authentication", "Supabase / OAuth sign-in" },
        { DashboardModuleId::Logs,
          "Logs", "Live application log viewer" },
    };
    if (count != nullptr) {
        *count = sizeof(entries) / sizeof(entries[0]);
    }
    return entries;
}

} // namespace answered
