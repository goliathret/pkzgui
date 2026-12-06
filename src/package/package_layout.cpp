#include "package/package_layout.h"
#include <unordered_map>

namespace
{
    struct Position
    {
        CMChunk* chunk;
        uint64_t offset;
        uint64_t length;
    };

    uint64_t Measure(CMChunk& chunk, uint64_t offset, std::vector<Position>& positions,
        std::unordered_map<uint64_t, uint64_t>& posts)
    {
        uint64_t end = offset + chunk.HeaderSize();
        if (chunk.GetHasChildren())
            for (auto& child : chunk.children)
                end = Measure(child, end, positions, posts);
        else
            end += chunk.data.size();
        const uint64_t length = end - offset - chunk.HeaderSize();
        if (!chunk.HasWideLength() && length > UINT32_MAX)
            throw std::runtime_error("Edited chunk exceeds its 32-bit length field.");
        positions.push_back({&chunk, offset, length});
        if (chunk.GetMaskedID() == Gen_PostLoadData && chunk.offset && !posts.emplace(chunk.offset, offset).second)
            throw std::runtime_error("Ambiguous post-load chunk positions.");
        return end;
    }
}

void RelayoutPackage(PKPackage& package, uint64_t start)
{
    std::vector<Position> positions;
    std::unordered_map<uint64_t, uint64_t> posts;
    for (auto& root : package.rootChunks)
        start = Measure(root, start, positions, posts);

    struct Patch { uint8_t* bytes; size_t size; uint64_t value; bool little; };
    std::vector<Patch> patches;
    for (const auto& position : positions)
    {
        auto& chunk = *position.chunk;
        if (chunk.GetMaskedID() != GenSub_ResourceHeader)
            continue;
        const CMChunkResourceHeader header(chunk);
        const uint64_t old = header.GetDataOffset();
        if (!old || old == UINT32_MAX || old == UINT64_MAX)
            continue;
        const auto target = posts.find(old);
        if (target == posts.end())
            throw std::runtime_error("Cannot locate post-load data for " + header.GetName());
        if (!header.bWideOffset && target->second > UINT32_MAX)
            throw std::runtime_error("Edited package exceeds a 32-bit resource offset.");
        const size_t at = header.bWideOffset || header.version <= 3 ? 16 : 12;
        patches.push_back({chunk.data.data() + at, header.bWideOffset ? 8u : 4u, target->second, chunk.isLittleEndian});
    }
    for (const auto& patch : patches)
        for (size_t i = 0; i < patch.size; ++i)
            patch.bytes[patch.little ? i : patch.size - 1 - i] = uint8_t(patch.value >> (8 * i));
    for (const auto& position : positions)
    {
        position.chunk->length = position.length;
        position.chunk->offset = position.offset;
    }
}

const CMChunk* FindLibraryResource(const PKPackage& package, const CMChunkResourceHeader& resource)
{
    return package.FindChunkIf([&](const CMChunk& chunk) {
        const auto* header = chunk.GetMaskedID() == GenSub_Resource ? chunk.FindChild(GenSub_ResourceHeader) : nullptr;
        return header && CMChunkResourceHeader(*header).IsSameResource(resource);
    });
}
