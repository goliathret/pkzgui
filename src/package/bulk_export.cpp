#include "package/bulk_export.h"
#include "audio/audio.h"
#include "model/gltf_export.h"
#include "model/model_preview.h"
#include "platform/platform.h"
#include "Resource/RZGeometry.h"
#include <algorithm>
#include <cctype>
#include <set>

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

    std::string Lowercase(std::string text)
    {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
        return text;
    }

    void ExportModel(const PKPackage& package, const CMChunkResourceHeader& header, const std::filesystem::path& path)
    {
        const RZGeometry geometry = RZGeometry::Load(package, header);
        if (path.extension() == ".obj")
        {
            ExportGeometryObj(geometry, header.GetName(), path.u8string());
            return;
        }
        std::vector<GlbTextureImage> images;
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
}

BulkExportCounts CountExportable(const PKPackage& package)
{
    BulkExportCounts counts;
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

size_t BulkExport::Start(const PKPackage& package, const std::filesystem::path& folder, const BulkExportOptions& options)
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
        jobs.push_back({header, folder / directory / std::filesystem::u8path(file)});
    });
    for (const Job& job : jobs)
        std::filesystem::create_directories(job.path.parent_path());

    done = 0;
    cancelled = false;
    total = jobs.size();
    task = std::async(std::launch::async, [this, &package, jobs = std::move(jobs)] { return Run(package, jobs); });
    return total;
}

BulkExport::Result BulkExport::Run(const PKPackage& package, const std::vector<Job>& jobs)
{
    Result result;
    for (const Job& job : jobs)
    {
        if (cancelled)
        {
            result.cancelled = true;
            break;
        }
        {
            const std::lock_guard lock(mutex);
            current = job.header.GetName();
        }
        try
        {
            switch (job.header.GetResourceType())
            {
            case kCMResourceType_Texture:
                ExtractTexture(package, job.header, job.path.u8string());
                break;
            case kCMResourceType_AudioSample:
                ExportWav(RZAudioSample::Load(package, job.header), job.path);
                break;
            default:
                ExportModel(package, job.header, job.path);
                break;
            }
            ++result.written;
        }
        catch (const std::exception& error)
        {
            result.failures.push_back(job.header.GetName() + ": " + error.what());
        }
        ++done;
    }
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
