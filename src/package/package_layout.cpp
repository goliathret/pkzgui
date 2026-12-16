#include "package/package_layout.h"
#include "Resource/RZTexture.h"
#include <unordered_map>
#include <map>
#include <tuple>

namespace
{
    struct OffsetPatch
    {
        uint8_t* bytes;
        size_t size;
        uint64_t value;
        bool little;

        void Apply() const
        {
            for (size_t i = 0; i < size; ++i)
                bytes[little ? i : size - 1 - i] = uint8_t(value >> (8 * i));
        }
    };

    OffsetPatch MoveOffset(CMChunk& chunk, const CMChunkResourceHeader& header, uint64_t value)
    {
        if (!header.bWideOffset && value > UINT32_MAX)
            throw std::runtime_error("Edited package exceeds a 32-bit resource offset.");
        const size_t at = header.bWideOffset || header.version <= 3 ? 16 : 12;
        return {chunk.data.data() + at, header.bWideOffset ? 8u : 4u, value, chunk.isLittleEndian};
    }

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
        if ((chunk.GetMaskedID() == Gen_PostLoadData || chunk.GetMaskedID() == Gen_TextureHiMips) &&
            chunk.offset && !posts.emplace(chunk.offset, offset).second)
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

    std::vector<OffsetPatch> patches;
    for (const auto& position : positions)
    {
        auto& chunk = *position.chunk;
        if (chunk.GetMaskedID() == GenSub_Resource)
            if (const auto* high = RZTexture::HighMipsContainer(package, chunk))
            {
                auto* texture = const_cast<CMChunk*>(RZTexture::HighMipsOffsetChunk(chunk));
                const uint64_t offset = posts.at(high->offset);
                if (!texture->HasWideLength() && offset > UINT32_MAX)
                    throw std::runtime_error("Edited package exceeds a 32-bit high mip offset.");
                patches.push_back({texture->data.data(), texture->data.size(), offset, false});
            }
        if (chunk.GetMaskedID() != GenSub_ResourceHeader)
            continue;
        const CMChunkResourceHeader header(chunk);
        const uint64_t old = header.GetDataOffset();
        if (!old || old == UINT32_MAX || old == UINT64_MAX)
            continue;
        const auto target = posts.find(old);
        if (target == posts.end())
            throw std::runtime_error("Cannot locate post-load data for " + header.GetName());
        patches.push_back(MoveOffset(chunk, header, target->second));
    }
    for (const auto& patch : patches)
        patch.Apply();
    for (const auto& position : positions)
    {
        position.chunk->length = position.length;
        position.chunk->offset = position.offset;
    }
}

size_t RepairResourceOffsets(PKPackage& package)
{
    const auto identity = [](const CMChunkResourceHeader& h) {
        return std::make_tuple(h.uiResourceType, h.uiCRC, h.uiLanguageMask, h.uiQualityLevel, h.GetName());
    };
    using Identity = decltype(identity(std::declval<CMChunkResourceHeader>()));
    std::map<Identity, std::optional<uint64_t>> locations;
    std::vector<OffsetPatch> repairs;
    // Some modded packages retain offsets from the original pak in their library headers.
    package.ForEachChunk([&](const CMChunk& chunk) {
        if (chunk.GetMaskedID() != Gen_PostLoadData)
            return;
        const auto* raw = chunk.FindChild(GenSub_ResourceHeader);
        if (!raw || raw->data.size() < CMChunkResourceHeader::kSize32)
            return;
        const CMChunkResourceHeader h(*raw);
        const auto result = locations.emplace(identity(h), chunk.offset);
        if (!result.second)
            result.first->second.reset();
        if (h.uiDataOffset && h.uiDataOffset != chunk.offset && h.uiDataOffset != UINT32_MAX &&
            h.uiDataOffset != UINT64_MAX)
            repairs.push_back(MoveOffset(*const_cast<CMChunk*>(raw), h, chunk.offset));
    });
    package.ForEachChunk([&](const CMChunk& chunk) {
        if (chunk.GetMaskedID() != GenSub_Resource)
            return;
        const auto* raw = chunk.FindChild(GenSub_ResourceHeader);
        if (!raw || raw->data.size() < CMChunkResourceHeader::kSize32)
            return;
        const CMChunkResourceHeader h(*raw);
        if (!h.uiDataOffset || h.uiDataOffset == UINT32_MAX || h.uiDataOffset == UINT64_MAX)
            return;
        const auto found = locations.find(identity(h));
        if (found != locations.end() && found->second && h.uiDataOffset != *found->second)
            repairs.push_back(MoveOffset(*const_cast<CMChunk*>(raw), h, *found->second));
    });
    for (const auto& patch : repairs)
        patch.Apply();
    return repairs.size();
}

const CMChunk* FindLibraryResource(const PKPackage& package, const CMChunkResourceHeader& resource)
{
    return package.FindChunkIf([&](const CMChunk& chunk) {
        const auto* header = chunk.GetMaskedID() == GenSub_Resource ? chunk.FindChild(GenSub_ResourceHeader) : nullptr;
        return header && CMChunkResourceHeader(*header).IsSameResource(resource);
    });
}
