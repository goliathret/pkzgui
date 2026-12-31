#include "package/bulk_export.h"
#include "audio/audio.h"
#include "model/glb_export.h"
#include "model/model_preview.h"
#include "platform/platform.h"
#include "Resource/RZGeometry.h"
#include <algorithm>
#include <set>
#include <thread>

namespace
{
    template<typename Visit>
    void ForEachResource(const PKPackage& package, Visit&& visit)
    {
        package.ForEachChunk([&](const CMChunk& chunk) {
            const CMChunk* header =
                chunk.GetMaskedID() == GenSub_Resource ? chunk.FindChild(GenSub_ResourceHeader) : nullptr;
            if (!header)
                return;
            try
            {
                visit(CMChunkResourceHeader(*header));
            }
            catch (const std::exception&)
            {
            }
        });
    }

    void ExportModel(const PKPackage& package, const CMChunkResourceHeader& header, const std::filesystem::path& path)
    {
        const RZGeometry geometry = RZGeometry::Load(package, header);
        if (path.extension() == ".obj")
        {
            ExportGeometryObj(geometry, header.GetName(), path.u8string());
            return;
        }
        std::vector<GlbTexture> images;
        for (size_t i = 0; i < geometry.materials.size(); ++i)
        {
            const auto texture = RZTexture::FindHeader(package, geometry.materials[i].textureCRC,
                header.GetLanguageMask(), header.GetQualityLevel());
            if (!texture)
                continue;
            if (auto image = LoadGlbTexture(package, *texture, geometry.materials[i].name, i))
                images.push_back(std::move(*image));
        }
        ExportGeometryGlb(path.u8string(), geometry, images);
    }

    void ExportResource(const PKPackage& package, const CMChunkResourceHeader& header, const std::filesystem::path& path)
    {
        switch (header.GetResourceType())
        {
        case kCMResourceType_Texture:
            ExtractTexture(package, header, path);
            break;
        case kCMResourceType_AudioSample:
            ExportWav(RZAudioSample::Load(package, header), path);
            break;
        default:
            ExportModel(package, header, path);
            break;
        }
    }

    bool IsExtractable(const PKModPack::File& file)
    {
        return file.chunk && PKModPack::IsSafePath(file.path);
    }
}

BulkExportCounts CountExportable(const PKPackage& package, const PKModPack* mod)
{
    BulkExportCounts counts;
    if (mod)
        counts.files = size_t(std::count_if(mod->Files().begin(), mod->Files().end(), IsExtractable));
    ForEachResource(package, [&](const CMChunkResourceHeader& header) {
        const auto type = header.GetResourceType();
        counts.textures += type == kCMResourceType_Texture;
        counts.sounds += type == kCMResourceType_AudioSample;
        counts.models += type == kCMResourceType_Geometry;
    });
    return counts;
}

BulkExport::~BulkExport()
{
    Cancel();
    if (task.valid())
        task.wait();
}

size_t BulkExport::Start(const PKPackage& package, const PKModPack* mod, const std::filesystem::path& folder,
    const BulkExportOptions& options)
{
    if (IsRunning())
        throw std::runtime_error("An extraction is already running.");
    std::vector<Job> jobs;
    std::set<std::string> used;
    ForEachResource(package, [&](const CMChunkResourceHeader& header) {
        const auto type = header.GetResourceType();
        std::string directory, extension;
        if (type == kCMResourceType_Texture && options.textures)
            directory = "textures", extension = ImageFormatExtension(options.textureFormat);
        else if (type == kCMResourceType_AudioSample && options.sounds)
            directory = "sounds", extension = "wav";
        else if (type == kCMResourceType_Geometry && options.models)
            directory = "models", extension = options.modelsAsObj ? "obj" : "glb";
        else
            return;
        const std::string base = SanitizeFileName(header.GetName());
        std::string file = base + "." + extension;
        for (int copy = 2; !used.insert(Lowercase(directory + "/" + file)).second; ++copy)
            file = base + "_" + std::to_string(copy) + "." + extension;
        jobs.push_back({header.GetName(), folder / directory / std::filesystem::u8path(file),
            [&package, header](const std::filesystem::path& path) { ExportResource(package, header, path); }});
    });
    if (mod && options.files)
        for (const auto& file : mod->Files())
            if (IsExtractable(file))
                jobs.push_back({file.path, folder / std::filesystem::u8path(file.path),
                    [file](const std::filesystem::path& path) { ExtractModFile(file, path); }});
    return Start(std::move(jobs));
}

size_t BulkExport::Start(std::vector<Job> jobs, size_t workers)
{
    if (IsRunning())
        throw std::runtime_error("An extraction is already running.");
    std::set<std::filesystem::path> folders;
    for (const Job& job : jobs)
        folders.insert(job.path.parent_path());
    for (const auto& folder : folders)
        std::filesystem::create_directories(folder);

    done = 0;
    cancelled = false;
    total = jobs.size();
    task = std::async(std::launch::async, [this, workers, jobs = std::move(jobs)] { return Run(jobs, workers); });
    return total;
}

BulkExport::Result BulkExport::Run(const std::vector<Job>& jobs, size_t workers)
{
    Result result;
    std::atomic<size_t> next{0};
    const auto work = [&] {
        for (size_t i; !cancelled && (i = next++) < jobs.size();)
        {
            const Job& job = jobs[i];
            {
                const std::lock_guard lock(mutex);
                current = job.name;
            }
            std::string failure;
            try
            {
                job.write(job.path);
            }
            catch (const std::exception& error)
            {
                failure = job.name + ": " + error.what();
            }
            const std::lock_guard lock(mutex);
            if (failure.empty())
                ++result.written;
            else
                result.failures.push_back(std::move(failure));
            ++done;
        }
    };
    std::vector<std::thread> helpers;
    for (size_t i = 1; i < workers; ++i)
        helpers.emplace_back(work);
    work();
    for (auto& helper : helpers)
        helper.join();
    result.cancelled = cancelled && done < jobs.size();
    return result;
}

std::string BulkExport::Current() const
{
    const std::lock_guard lock(mutex);
    return current;
}

std::optional<BulkExport::Result> BulkExport::Poll()
{
    if (!task.valid() || task.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return std::nullopt;
    return task.get();
}
