#pragma once

#include <memory>
#include <string>
#include <vector>

#include "ai/AiProvider.h"

namespace answered::ai {

// Owns the available providers. Registration happens during application
// startup (before requests run); lookup is read-only afterwards.
//
// Registration rules (Phase 9F-F):
//   - The registry owns every registered provider (unique_ptr).
//   - A provider id must be 1-64 characters of [A-Za-z0-9._-].
//   - Duplicate ids are rejected deterministically; an existing provider is
//     never replaced.
//   - Failures return false and set lastRegistrationError().
class ProviderRegistry
{
public:
    ProviderRegistry() = default;
    ProviderRegistry(const ProviderRegistry&) = delete;
    ProviderRegistry& operator=(const ProviderRegistry&) = delete;

    bool registerProvider(std::unique_ptr<Provider> provider);
    Provider* find(const std::string& id) const;
    Provider* defaultProvider() const;
    std::vector<const Provider*> all() const;
    size_t size() const { return m_providers.size(); }
    void clear();

    // Non-secret diagnostic for the last rejected registration ("" after a
    // successful one).
    const std::string& lastRegistrationError() const { return m_lastRegistrationError; }

private:
    std::vector<std::unique_ptr<Provider>> m_providers;
    std::string m_lastRegistrationError;
};

} // namespace answered::ai
