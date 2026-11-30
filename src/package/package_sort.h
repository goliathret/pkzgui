#pragma once
#include "package/package_session.h"
#include <string>
#include <unordered_map>
#include <vector>

enum class SortKey
{
    Package,
    Name,
    Type,
    ID,
    Size,
    Edited,
};

constexpr const char* kSortKeyNames[] = {"Package order", "Name", "Type", "ID", "Size", "Last edited"};

class ChunkSorter
{
public:
    SortKey key = SortKey::Package;
    bool descending = false;

    bool Update(const PackageSession& session);
    const std::vector<const CMChunk*>& Children(const CMChunk* parent);
    bool Before(const CMChunk* a, const CMChunk* b) const;

private:
    struct Keys
    {
        std::string name;
        std::string type;
        uint64_t id = 0;
        uint64_t edited = 0;
    };

    uint64_t Index(const PackageSession& session, const CMChunk& chunk);

    SelectionKey built;
    SortKey builtKey = SortKey::Package;
    bool builtDescending = false;
    const PKPackage* package = nullptr;
    std::unordered_map<const CMChunk*, Keys> keys;
    std::unordered_map<const CMChunk*, std::vector<const CMChunk*>> children;
};
