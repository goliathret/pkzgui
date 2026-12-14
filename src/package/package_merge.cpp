#include "package/package_layout.h"
#include "Resource/RZTexture.h"
#include "package/package_session.h"
#include "platform/platform.h"
#include <algorithm>
#include <set>
#include <tuple>

namespace
{
    using ResourceKey = std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>;

    ResourceKey Key(const CMChunkResourceHeader& header)
    {
        return {header.uiResourceType, header.uiCRC, header.uiLanguageMask, header.uiQualityLevel};
    }

    uint32_t Slots(const CMChunk& info)
    {
        if (info.data.size() != 4)
            throw std::runtime_error("Unsupported resource library slot count.");
        size_t at = 0;
        return info.Read<uint32_t>(at);
    }

    void MergePreloads(CMChunk& target, const CMChunk& source)
    {
        auto* list = target.FindChild(GenSub_LibPreloadList);
        if (!list)
        {
            target.AddChild(source);
            return;
        }
        if (list->version != source.version || (list->data.size() % 4) || (source.data.size() % 4))
            throw std::runtime_error("Incompatible resource preload lists.");
        std::set<uint32_t> ids;
        for (size_t at = 0; at < list->data.size();)
            ids.insert(list->Read<uint32_t>(at));
        for (size_t at = 0; at < source.data.size();)
        {
            const auto crc = source.Read<uint32_t>(at);
            if (ids.insert(crc).second)
                list->Append(crc);
        }
    }

    struct MergeCounts { size_t added = 0, skipped = 0; };

    void MergeLibrary(CMChunk& target, const CMChunk& source, const PKPackage& donor, std::set<uint64_t>& posts,
                      MergeCounts& counts, bool newLibrary)
    {
        if (target.version != source.version || target.HasWideLength() != source.HasWideLength())
            throw std::runtime_error("Incompatible versions of " + ToString(source.GetIDToEnum()));
        std::set<ResourceKey> existing;
        for (const auto* resource : target.FindChildren(GenSub_Resource))
        {
            const auto* header = resource->FindChild(GenSub_ResourceHeader);
            if (!header)
                throw std::runtime_error("Destination resource has no header.");
            existing.insert(Key(CMChunkResourceHeader(*header)));
        }
        size_t added = 0, skipped = 0;
        for (const auto* resource : source.FindChildren(GenSub_Resource))
        {
            const auto* chunk = resource->FindChild(GenSub_ResourceHeader);
            if (!chunk)
                throw std::runtime_error("Incoming resource has no header.");
            const CMChunkResourceHeader header(*chunk);
            if (!existing.insert(Key(header)).second)
            {
                ++skipped;
                continue;
            }
            if (header.GetDataOffset() && header.GetDataOffset() != UINT32_MAX && header.GetDataOffset() != UINT64_MAX)
                posts.insert(header.GetDataOffset());
            if (const auto* highMips = RZTexture::HighMipsContainer(donor, *resource))
                posts.insert(highMips->offset);
            // Retail libraries place preload lists after the resource records.
            const auto preload = std::find_if(target.children.begin(), target.children.end(),
                [](const CMChunk& child) { return child.GetMaskedID() == GenSub_LibPreloadList; });
            target.children.insert(preload, *resource);
            ++added;
        }
        counts.added += added;
        counts.skipped += skipped;
        if (!added)
            return;
        if (!newLibrary)
        {
            for (const auto& child : source.children)
            {
                const uint32_t id = child.GetMaskedID();
                if (id == GenSub_Resource || id == GenSub_Info || id == GenSub_LibPreloadList)
                    continue;
                const auto* original = target.FindChild(id);
                if (!original || original->version != child.version || original->GetHasChildren() ||
                    child.GetHasChildren() || original->data != child.data)
                    throw std::runtime_error("Cannot combine differing " + ToString(child.GetIDToEnum()) +
                                             " metadata in " + ToString(source.GetIDToEnum()));
            }
        }
        if (auto* info = target.FindChild(GenSub_Info))
        {
            const auto* sourceInfo = source.FindChild(GenSub_Info);
            const uint64_t donorSlots = sourceInfo ? Slots(*sourceInfo) : added + skipped;
            const uint64_t slots = Slots(*info) + std::max<uint64_t>(added, donorSlots > skipped ? donorSlots - skipped : 0);
            if (slots > UINT32_MAX)
                throw std::runtime_error("Too many merged library slots.");
            info->data.clear();
            info->Append(uint32_t(slots));
        }
        if (const auto* list = source.FindChild(GenSub_LibPreloadList))
            MergePreloads(target, *list);
    }

    void CheckFormat(const PKPackage& target, const PKPackage& source)
    {
        const auto* a = target.FindRoot(Root);
        const auto* b = source.FindRoot(Root);
        if (!a || !b || !a->GetHasChildren() || !b->GetHasChildren() || a->version != b->version ||
            a->HasWideLength() != b->HasWideLength() || target.isLittleEndian != source.isLittleEndian)
            throw std::runtime_error("Merge requires compatible package roots and byte order.");
        const auto header = [](const PKPackage& pkg) {
            return pkg.FindChunkIf([](const CMChunk& c) { return c.GetMaskedID() == GenSub_ResourceHeader; });
        };
        const auto* h1 = header(target);
        const auto* h2 = header(source);
        if (h1 && h2 && (h1->version != h2->version ||
            CMChunkResourceHeader(*h1).bWideOffset != CMChunkResourceHeader(*h2).bWideOffset))
            throw std::runtime_error("The packages use different resource header formats.");
        const auto* context = a->FindChild(Gen_ExportContext);
        const auto* incoming = b->FindChild(Gen_ExportContext);
        if (context && incoming && context->data != incoming->data)
            throw std::runtime_error("The packages use different export contexts.");
    }
}

bool PackageSession::Merge(const std::string& sourcePath)
{
    if (!package || IsLoading())
        return false;
    try
    {
        PKPackage donor;
        donor.ReadFromMemoryAutoEndian(ReadFile(std::filesystem::u8path(sourcePath)));
        CheckFormat(*package, donor);
        RepairResourceOffsets(donor);
        auto merged = std::make_unique<PKPackage>(*package);
        // Disjoint temporary offsets distinguish the two packages' post-load records during assembly.
        RelayoutPackage(donor, merged->GetPackageSize());
        auto* root = merged->FindRoot(Root);
        const auto* incoming = donor.FindRoot(Root);
        std::set<uint64_t> posts;
        MergeCounts counts;
        for (auto it = incoming->children.begin(); it != incoming->children.end(); ++it)
        {
            if (!it->FindChild(GenSub_Resource))
                continue;
            auto* library = root->FindChild(it->GetMaskedID());
            const bool newLibrary = !library;
            if (newLibrary)
            {
                CMChunk empty = *it;
                auto& children = empty.children;
                children.erase(std::remove_if(children.begin(), children.end(), [](const CMChunk& child) {
                    return child.GetMaskedID() == GenSub_Resource || child.GetMaskedID() == GenSub_LibPreloadList;
                }), children.end());
                if (auto* info = empty.FindChild(GenSub_Info))
                {
                    Slots(*info);
                    info->data.assign(4, 0);
                }
                // Insert before the next library common to both packages (or before post-load data).
                auto next = std::find_if(std::next(it), incoming->children.end(), [&](const CMChunk& c) {
                    return root->FindChild(c.GetMaskedID()) != nullptr;
                });
                auto position = std::find_if(root->children.begin(), root->children.end(), [&](const CMChunk& c) {
                    return c.GetMaskedID() == Gen_PostLoadData ||
                           (next != incoming->children.end() && c.GetMaskedID() == next->GetMaskedID());
                });
                library = &*root->children.insert(position, std::move(empty));
            }
            MergeLibrary(*library, *it, donor, posts, counts, newLibrary);
        }
        if (!counts.added && !counts.skipped)
            throw std::runtime_error("No resource libraries found in the incoming package.");
        if (counts.added)
        {
            const bool nested = root->FindChild(Gen_PostLoadData) ||
                (!merged->FindRoot(Gen_PostLoadData) && !donor.FindRoot(Gen_PostLoadData));
            for (const auto offset : posts)
            {
                const auto* post = donor.FindRootAtOffset(offset);
                if (!post || (post->GetMaskedID() != Gen_PostLoadData && post->GetMaskedID() != Gen_TextureHiMips))
                    throw std::runtime_error("An incoming resource is missing its post-load data.");
                if (nested)
                    root->AddChild(*post);
                else
                    merged->rootChunks.push_back(*post);
            }
            RelayoutPackage(*merged);
            package = std::move(merged);
            selected = package->FindRoot(Root);
            dirty = true;
            ++revision;
        }
        status = "Merged " + std::to_string(counts.added) + " resource(s). Kept " +
                 std::to_string(counts.skipped) + " existing resource(s).";
        error.clear();
        return true;
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
        return false;
    }
}
