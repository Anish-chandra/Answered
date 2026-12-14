#include "pch.h"
#include "ai/AiProviderRegistry.h"

#include "core/Logger.h"

#include <string>
#include <utility>

namespace answered::ai {

namespace {

// Provider ids become lookup keys and (for credentials) file names, so they
// are restricted to a conservative character set and bounded length.
bool isValidProviderId(const std::string& id)
{
    if (id.empty() || id.size() > 64) {
        return false;
    }
    for (const char ch : id) {
        const bool allowed = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
        if (!allowed) {
            return false;
        }
    }
    return true;
}

} // namespace

bool ProviderRegistry::registerProvider(std::unique_ptr<Provider> provider)
{
    m_lastRegistrationError.clear();

    if (!provider) {
        m_lastRegistrationError = "The provider is null.";
        Logger::get().warn("Provider registration rejected: " + m_lastRegistrationError);
        return false;
    }

    const char* rawId = provider->id();
    const std::string id = rawId != nullptr ? rawId : "";
    if (!isValidProviderId(id)) {
        m_lastRegistrationError = "Provider id '" + id +
            "' is empty or malformed (allowed: 1-64 characters of A-Z a-z 0-9 . _ -).";
        Logger::get().warn("Provider registration rejected: " + m_lastRegistrationError);
        return false;
    }

    if (find(id) != nullptr) {
        m_lastRegistrationError = "Provider id '" + id + "' is already registered.";
        Logger::get().warn("Provider registration rejected: " + m_lastRegistrationError);
        return false;
    }

    m_providers.push_back(std::move(provider));
    return true;
}

Provider* ProviderRegistry::find(const std::string& id) const
{
    for (const auto& provider : m_providers) {
        if (id == provider->id()) {
            return provider.get();
        }
    }
    return nullptr;
}

Provider* ProviderRegistry::defaultProvider() const
{
    return m_providers.empty() ? nullptr : m_providers.front().get();
}

std::vector<const Provider*> ProviderRegistry::all() const
{
    std::vector<const Provider*> result;
    result.reserve(m_providers.size());
    for (const auto& provider : m_providers) {
        result.push_back(provider.get());
    }
    return result;
}

void ProviderRegistry::clear()
{
    m_providers.clear();
    m_lastRegistrationError.clear();
}

} // namespace answered::ai
