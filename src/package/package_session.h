#pragma once
#include "Package/PKModPack.h"
#include "Package/PKPackage.h"
#include "Resource/ResourceHeader.h"
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct PackageSource
{
    std::string path;
    std::string name;
    std::string parent;
};

struct PackageSession
{
    std::unique_ptr<PKPackage> package;
    std::optional<PKModPack> mod;
    const CMChunk* selected = nullptr;
    std::string path;
    std::string name;
    std::string parent;
    std::string status = "No package loaded.";
    std::string error;
    bool dirty = false;
    uint64_t revision = 0;

    bool Load(const std::string& packagePath);
    bool BeginLoad(const std::string& packagePath);
    bool BeginLoad(std::vector<uint8_t> bytes, PackageSource source);
    void PollLoad();
    bool IsLoading() const { return pending.valid(); }
    bool Merge(const std::string& sourcePath);
    const PKModPack* Mod() const { return mod ? &*mod : nullptr; }
    enum class SaveFormat { Preserve, Decompressed };
    bool Save(const std::string& destination, SaveFormat format = SaveFormat::Preserve);

    std::optional<CMChunkResourceHeader> SelectedResource() const;
    void MarkEdited(std::string message, const CMChunkResourceHeader& resource);
    uint64_t EditRevision(const CMChunkResourceHeader& resource) const;

private:
    void Read(const std::vector<uint8_t>& bytes, const PackageSource& source);
    void Adopt(PackageSession&& loaded);
    bool Begin(std::function<void(PackageSession&)> load);

    std::vector<uint8_t> savedBytes;
    std::vector<std::pair<CMChunkResourceHeader, uint64_t>> edits;
    std::future<std::unique_ptr<PackageSession>> pending;
};

struct SelectionKey
{
    const PKPackage* package = nullptr;
    const CMChunk* chunk = nullptr;
    uint64_t revision = 0;

    static SelectionKey Of(const PackageSession& session)
    {
        return {session.package.get(), session.selected, session.revision};
    }

    bool SameChunk(const SelectionKey& other) const { return package == other.package && chunk == other.chunk; }
    bool operator==(const SelectionKey& other) const { return SameChunk(other) && revision == other.revision; }
    bool operator!=(const SelectionKey& other) const { return !(*this == other); }
};
