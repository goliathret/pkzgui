#include "package/package_session.h"
#include "package/package_layout.h"
#include "platform/platform.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace
{
    std::string DescribePackage(const std::string& path, const PKPackage& package)
    {
        std::string description = path + (package.wasCompressed ? " (compressed, " : " (raw, ") +
                                  (package.isLittleEndian ? "little-endian)" : "big-endian)");
        if (!package.warnings.empty())
            description += " - recovered " + std::to_string(package.warnings.size()) +
                           " malformed texture container(s); save to repair their lengths";
        return description;
    }

    std::optional<size_t> PatchInPlace(const std::filesystem::path& target, const std::filesystem::path& source,
        const std::vector<uint8_t>& before, const std::vector<uint8_t>& after)
    {
        std::error_code error;
        if (!std::filesystem::equivalent(target, source, error) || before.size() != after.size() ||
            std::filesystem::file_size(target, error) != after.size())
            return std::nullopt;

        std::fstream file(target, std::ios::binary | std::ios::in | std::ios::out);
        if (!file.is_open())
            return std::nullopt;

        size_t changed = 0;
        for (size_t i = 0; i < after.size();)
        {
            if (after[i] == before[i])
            {
                ++i;
                continue;
            }
            const size_t start = i;
            while (i < after.size() && after[i] != before[i])
                ++i;
            file.seekp(static_cast<std::streamoff>(start));
            file.write(reinterpret_cast<const char*>(after.data() + start), static_cast<std::streamsize>(i - start));
            changed += i - start;
        }
        file.close();
        if (!file)
            throw std::runtime_error("Write failed.");
        return changed;
    }
}

void PackageSession::Read(const std::vector<uint8_t>& bytes, const PackageSource& source)
{
    const std::string& shown = source.path.empty() ? source.name : source.path;
    PackageSession loaded;
    loaded.package = std::make_unique<PKPackage>();
    loaded.package->ReadFromMemoryAutoEndian(bytes);
    if (!source.path.empty())
        loaded.package->sourcePath = std::filesystem::u8path(source.path);
    if (loaded.package->rootChunks.empty())
        throw std::runtime_error("Package contains no chunks: " + shown);
    auto snapshot = loaded.package->wasCompressed ? loaded.package->Serialize() : bytes;
    loaded.status = DescribePackage(shown, *loaded.package);
    const size_t repairs = RepairResourceOffsets(*loaded.package);
    if (repairs)
        loaded.status += " - recovered " + std::to_string(repairs) + " stale post-load offset(s). Save to write the repair.";
    try
    {
        loaded.mod = PKModPack::Read(*loaded.package);
        if (loaded.mod)
            loaded.status += " - mod with " + std::to_string(loaded.mod->Files().size()) + " file(s)";
    }
    catch (const std::exception& ex)
    {
        loaded.status += std::string(" - ") + ex.what();
    }
    loaded.savedBytes = std::move(snapshot);
    loaded.path = source.path;
    loaded.name = source.name;
    loaded.parent = source.parent;
    Adopt(std::move(loaded));
}

void PackageSession::Adopt(PackageSession&& loaded)
{
    if (loaded.package)
    {
        mod = std::move(loaded.mod);
        package = std::move(loaded.package);
        savedBytes = std::move(loaded.savedBytes);
        path = std::move(loaded.path);
        name = std::move(loaded.name);
        parent = std::move(loaded.parent);
        status = std::move(loaded.status);
        selected = &package->rootChunks.front();
        dirty = false;
        edits.clear();
        ++revision;
    }
    error = std::move(loaded.error);
}

bool PackageSession::Load(const std::string& packagePath)
{
    try
    {
        Read(ReadFile(std::filesystem::u8path(packagePath)), {packagePath, FileName(packagePath), {}});
        return true;
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
        return false;
    }
}

bool PackageSession::Begin(std::function<void(PackageSession&)> load)
{
    if (IsLoading())
        return false;
    try
    {
        pending = std::async(std::launch::async, [load = std::move(load)] {
            auto result = std::make_unique<PackageSession>();
            load(*result);
            return result;
        });
        error.clear();
        return true;
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
        return false;
    }
}

bool PackageSession::BeginLoad(const std::string& packagePath)
{
    return Begin([packagePath](PackageSession& result) { result.Load(packagePath); });
}

bool PackageSession::BeginLoad(std::vector<uint8_t> bytes, PackageSource source)
{
    return Begin([bytes = std::move(bytes), source = std::move(source)](PackageSession& result) {
        try
        {
            result.Read(bytes, source);
        }
        catch (const std::exception& ex)
        {
            result.error = ex.what();
        }
    });
}

void PackageSession::PollLoad()
{
    if (!IsLoading() || pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try
    {
        Adopt(std::move(*pending.get()));
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
    }
}

bool PackageSession::Save(const std::string& destination, SaveFormat format)
{
    if (!package || IsLoading())
        return false;
    try
    {
        package->ComputeLengths();
        auto bytes = package->Serialize();
        const auto output = std::filesystem::u8path(destination);
        std::string result;
        if (format == SaveFormat::Decompressed)
        {
            WriteFile(output, bytes);
            package->wasCompressed = false;
            package->compressHeader = {};
            result = "Saved (decompressed package)";
        }
        else if (package->wasCompressed)
        {
            WriteFile(output, BUCompress::Compress(bytes, package->ContainerOptions()));
            result = "Saved (recompressed full file)";
        }
        else if (const auto changed = PatchInPlace(output, std::filesystem::u8path(path), savedBytes, bytes))
            result = "Saved (patched " + std::to_string(*changed) + " differing byte(s))";
        else
        {
            WriteFile(output, bytes);
            result = "Saved (full rewrite)";
        }
        savedBytes = std::move(bytes);
        path = destination;
        dirty = false;
        status = std::move(result);
        error.clear();
        return true;
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
        return false;
    }
}

std::optional<CMChunkResourceHeader> PackageSession::SelectedResource() const
{
    if (!package || !selected)
        return std::nullopt;
    return CMChunkResourceHeader::FindOwner(*package, *selected);
}

void PackageSession::MarkEdited(std::string message, const CMChunkResourceHeader& resource)
{
    package->ComputeLengths();
    dirty = true;
    ++revision;
    status = std::move(message);
    const auto edit = std::find_if(edits.begin(), edits.end(),
        [&](const auto& entry) { return entry.first.IsSameResource(resource); });
    if (edit == edits.end())
        edits.emplace_back(resource, revision);
    else
        edit->second = revision;
}

uint64_t PackageSession::EditRevision(const CMChunkResourceHeader& resource) const
{
    for (const auto& [edited, stamp] : edits)
        if (edited.IsSameResource(resource))
            return stamp;
    return 0;
}
