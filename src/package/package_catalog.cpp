#include "package/package_catalog.h"
#include <algorithm>

PackageCatalog PackageCatalog::Read(const CMChunk& chunk)
{
    if (chunk.GetMaskedID() != Gen_PackagesInfo || chunk.version != 1 || chunk.children.empty())
        throw std::runtime_error("Unsupported package catalog.");

    PackageCatalog catalog;
    for (const auto& child : chunk.children)
    {
        if (child.GetMaskedID() != PackageInfo)
            continue;
        constexpr size_t nameLength = 128;
        constexpr size_t dependencyLimit = 8;
        const size_t size = child.version == 1 ? 152 : child.version == 2 ? 160 : child.version == 3 ? 164 : 0;
        if (!size || child.data.size() != size)
            throw std::runtime_error("Unsupported package catalog entry layout.");

        size_t at = 0;
        const uint32_t id = child.Read<uint32_t>(at);
        const auto begin = child.data.begin() + at;
        const auto end = std::find(begin, begin + nameLength, uint8_t(0));
        Entry entry;
        entry.name.assign(begin, end);
        at += nameLength;
        const uint32_t count = child.Read<uint32_t>(at);
        if (count > dependencyLimit || entry.name.empty() || end == begin + nameLength)
            throw std::runtime_error("Invalid package catalog entry.");
        for (uint32_t i = 0; i < count; ++i)
            entry.dependencies.push_back(child.Read<uint16_t>(at));
        if (!catalog.entries.emplace(id, std::move(entry)).second)
            throw std::runtime_error("Duplicate package ID " + std::to_string(id) + ".");
    }
    if (catalog.entries.empty())
        throw std::runtime_error("The package catalog is empty.");
    std::map<uint32_t, bool> visited;
    std::vector<uint32_t> order;
    for (const auto& [id, entry] : catalog.entries)
    {
        catalog.Visit(id, visited, order);
        if (entry.dependencies.empty())
            catalog.roots.push_back(id);
        else
            catalog.entries.at(entry.dependencies.front()).children.push_back(id);
    }
    return catalog;
}

void PackageCatalog::Visit(uint32_t id, std::map<uint32_t, bool>& visited, std::vector<uint32_t>& order) const
{
    const auto [state, inserted] = visited.emplace(id, false);
    if (!inserted)
    {
        if (!state->second)
            throw std::runtime_error("Cycle at package ID " + std::to_string(id) + ".");
        return;
    }
    const auto entry = entries.find(id);
    if (entry == entries.end())
        throw std::runtime_error("Missing package ID " + std::to_string(id) + " in the catalog.");
    for (uint32_t dependency : entry->second.dependencies)
        Visit(dependency, visited, order);
    state->second = true;
    order.push_back(id);
}

std::vector<uint32_t> PackageCatalog::LoadOrder(uint32_t id) const
{
    std::map<uint32_t, bool> visited;
    std::vector<uint32_t> order;
    Visit(id, visited, order);
    return order;
}

std::filesystem::path FindCatalogPackage(const std::filesystem::path& directory, const std::string& name)
{
    if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:") != std::string::npos)
        return {};
    for (const char* extension : {".pkz", ".pak", ".PKZ", ".PAK"})
    {
        const auto candidate = directory / std::filesystem::u8path(name + extension);
        std::error_code error;
        if (std::filesystem::is_regular_file(candidate, error))
            return candidate;
    }
    return {};
}
