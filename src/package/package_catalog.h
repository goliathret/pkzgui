#pragma once

#include "Package/CMChunk.h"
#include <filesystem>
#include <map>

struct PackageCatalog
{
    struct Entry
    {
        std::string name;
        std::vector<uint32_t> dependencies;
        std::vector<uint32_t> children;
    };

    std::map<uint32_t, Entry> entries;
    std::vector<uint32_t> roots;

    static PackageCatalog Read(const CMChunk& chunk);
    std::vector<uint32_t> LoadOrder(uint32_t id) const;

private:
    void Visit(uint32_t id, std::map<uint32_t, bool>& visited, std::vector<uint32_t>& order) const;
};

std::filesystem::path CatalogPackagePath(const std::filesystem::path& directory, const std::string& name);
