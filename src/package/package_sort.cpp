#include "package/package_sort.h"
#include "package/package_search.h"
#include <algorithm>
#include <cctype>
#include <tuple>

namespace
{
    std::string Lowercase(std::string text)
    {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
        return text;
    }

    std::optional<CMChunkResourceHeader> ResourceOf(const CMChunk& chunk)
    {
        const CMChunk* header =
            chunk.GetMaskedID() == GenSub_Resource ? chunk.FindChild(GenSub_ResourceHeader) : nullptr;
        if (!header)
            return std::nullopt;
        try
        {
            return CMChunkResourceHeader(*header);
        }
        catch (const std::exception&)
        {
            return std::nullopt;
        }
    }
}

bool ChunkSorter::Update(const PackageSession& session)
{
    const SelectionKey current{session.package.get(), nullptr, session.revision};
    if (current == built && key == builtKey && descending == builtDescending)
        return false;
    built = current;
    builtKey = key;
    builtDescending = descending;
    package = session.package.get();
    keys.clear();
    children.clear();
    if (package && key != SortKey::Package)
        for (const CMChunk& root : package->rootChunks)
            Index(session, root);
    return true;
}

uint64_t ChunkSorter::Index(const PackageSession& session, const CMChunk& chunk)
{
    Keys entry;
    entry.name = Lowercase(PackageChunkLabel(chunk, session.Mod()));
    entry.type = Lowercase(ToString(chunk.GetIDToEnum()));
    entry.id = chunk.GetMaskedID();
    if (const auto resource = ResourceOf(chunk))
    {
        entry.type = Lowercase(PackageResourceTypeName(*resource));
        entry.id = resource->GetCRC();
        entry.edited = session.EditRevision(*resource);
    }
    for (const CMChunk& child : chunk.children)
        entry.edited = std::max(entry.edited, Index(session, child));
    return (keys[&chunk] = std::move(entry)).edited;
}

bool ChunkSorter::Before(const CMChunk* a, const CMChunk* b) const
{
    if (key == SortKey::Package)
        return false;
    const Keys& x = keys.at(descending ? b : a);
    const Keys& y = keys.at(descending ? a : b);
    switch (key)
    {
    case SortKey::Name:
        return x.name < y.name;
    case SortKey::Type:
        return std::tie(x.type, x.name) < std::tie(y.type, y.name);
    case SortKey::ID:
        return x.id < y.id;
    case SortKey::Size:
        return (descending ? b : a)->length < (descending ? a : b)->length;
    case SortKey::Edited:
        return x.edited > y.edited;
    default:
        return false;
    }
}

const std::vector<const CMChunk*>& ChunkSorter::Children(const CMChunk* parent)
{
    auto [entry, inserted] = children.try_emplace(parent);
    if (!inserted)
        return entry->second;
    const auto& source = parent ? parent->children : package->rootChunks;
    for (const CMChunk& child : source)
        entry->second.push_back(&child);
    if (key == SortKey::Package && descending)
        std::reverse(entry->second.begin(), entry->second.end());
    else
        std::stable_sort(entry->second.begin(), entry->second.end(),
            [this](const CMChunk* a, const CMChunk* b) { return Before(a, b); });
    return entry->second;
}
