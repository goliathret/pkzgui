#pragma once
#include "Package/PKModPack.h"
#include "Package/PKPackage.h"
#include "package/package_sort.h"
#include <optional>
#include <string>
#include <vector>

std::optional<CMChunkResourceHeader> ReadResourceHeader(const CMChunk& chunk);
std::string PackageResourceTypeName(const CMChunkResourceHeader& resource);
std::string TrimResourceType(const std::string& name);
std::string PackageChunkLabel(const CMChunk& chunk, const PKModPack* mod = nullptr);

class PackageSearch
{
public:
    struct Entry
    {
        const CMChunk* chunk;
        std::string label;
        std::string path;
        std::string text;
    };

    void Build(const PKPackage* package, const PKModPack* mod = nullptr);
    void Filter(const std::string& query);
    void Sort(const ChunkSorter& sorter);
    size_t Count() const { return matches.size(); }
    const Entry& Result(size_t index) const { return entries.at(matches.at(index)); }

private:
    void IndexChunk(const CMChunk& chunk, const std::string& path, const PKModPack* mod);

    std::vector<Entry> entries;
    std::vector<size_t> matches;
};
