#include "model/environment_export.h"
#include "model/gltf_export.h"
#include "package/package_layout.h"
#include <cmath>
#include <cctype>
#include "BaseUtils/BUPng.h"
#include <iterator>
#include <unordered_map>

size_t ExportEnvironmentGlb(const std::string& path, const PKPackage& package,
    const CMChunkResourceHeader& header, const RZEnvironment& environment)
{
    const auto* resource = FindLibraryResource(package, header);
    const auto* render = resource ? resource->FindChild(Env_Render) : nullptr;
    if (!render)
        throw std::runtime_error("Environment render data is missing.");

    RZGeometry geometry;
    geometry.name = environment.name;
    geometry.materials = environment.materials;
    std::vector<GlbMeshRange> meshes;
    std::vector<GlbSceneNode> nodes;
    const auto appendMesh = [&](size_t part) {
        auto decoded = environment.Geometry(part);
        const size_t mesh = meshes.size();
        meshes.push_back({environment.parts[part].name, geometry.meshes.size(), decoded.meshes.size()});
        geometry.meshes.insert(geometry.meshes.end(), std::make_move_iterator(decoded.meshes.begin()),
            std::make_move_iterator(decoded.meshes.end()));
        return mesh;
    };

    // The baked groups partition World geometry. Export each group once as an editable object.
    for (size_t part = 1; part < environment.parts.size(); ++part)
        if (!environment.parts[part].localSpace && !environment.parts[part].primitives.empty())
            nodes.push_back({environment.parts[part].name, appendMesh(part), std::nullopt});

    const auto* objects = render->FindChild(RenderOctree_Obj);
    const auto* instances = render->FindChild(RenderOctree_Instances);
    size_t placed = 0;
    if (instances && !instances->data.empty())
    {
        constexpr size_t instanceSize = 140;
        if (instances->version != 6 || instances->data.size() % instanceSize || !objects || objects->version != 13)
            throw std::runtime_error("Unsupported environment instance or object table.");

        // v13 uses byte offsets into the object table. RZEnvironment decodes the single-LOD records in this order.
        std::unordered_map<uint32_t, size_t> objectParts;
        size_t objectOffset = 0;
        for (size_t part = 0; part < environment.parts.size(); ++part)
        {
            if (!environment.parts[part].localSpace)
                continue;
            constexpr size_t headerSize = 60, itemSize = 44;
            if (objectOffset > UINT32_MAX || objectOffset > objects->data.size() ||
                objects->data.size() - objectOffset < headerSize)
                throw std::runtime_error("Truncated environment object table.");
            size_t lodOffset = objectOffset + 20;
            if (objects->Read<uint16_t>(lodOffset) != 1)
                throw std::runtime_error("Environment export requires single-LOD prop definitions.");
            objectParts.emplace(uint32_t(objectOffset), part);
            objectOffset += headerSize + environment.parts[part].primitives.size() * itemSize;
        }
        if (objectOffset != objects->data.size())
            throw std::runtime_error("Environment prop definitions do not cover the object table.");

        std::unordered_map<size_t, size_t> partMeshes;
        for (size_t start = 0; start < instances->data.size(); start += instanceSize)
        {
            size_t offset = start + 88;
            const auto found = objectParts.find(instances->Read<uint32_t>(offset));
            if (found == objectParts.end())
                throw std::runtime_error("Environment instance points to an unknown object.");
            const size_t part = found->second;
            if (environment.parts[part].primitives.empty())
                continue;
            offset = start;
            BUMatrix matrix;
            for (auto& column : matrix.m)
                for (auto& value : column)
                {
                    value = instances->Read<float>(offset);
                    if (!std::isfinite(value))
                        throw std::runtime_error("Environment instance has an invalid transform.");
                }

            auto [mesh, inserted] = partMeshes.try_emplace(part, meshes.size());
            if (inserted)
                appendMesh(part);
            nodes.push_back({environment.parts[part].name + " #" + std::to_string(start / instanceSize + 1),
                mesh->second, matrix});
            ++placed;
        }
    }

    std::vector<bool> used(geometry.materials.size(), false);
    for (const auto& mesh : geometry.meshes)
        used.at(mesh.material) = true;
    std::vector<GlbTextureImage> textures;
    for (size_t i = 0; i < used.size(); ++i)
    {
        if (!used[i])
            continue;
        const auto& material = geometry.materials[i];
        const auto findTexture = [&](uint32_t crc) {
            return RZTexture::FindHeader(package, crc, header.GetLanguageMask(), header.GetQualityLevel());
        };
        const auto texture = findTexture(material.textureCRC);
        const auto emissiveName = [](const CMChunkMaterialInfo::Sampler& sampler) {
            auto path = sampler.sourcePath;
            std::transform(path.begin(), path.end(), path.begin(),
                [](unsigned char c) { return char(std::tolower(c)); });
            const auto stemEnd = path.find_first_of("[.", path.find_last_of("\\/") + 1);
            return stemEnd >= 3 && stemEnd != std::string::npos && path.compare(stemEnd - 3, 3, "_em") == 0;
        };
        const auto isEmission = [&](const CMChunkMaterialInfo::Sampler& sampler) {
            if (!emissiveName(sampler) || !sampler.crc)
                return false;
            // The mesh supplies its base stage's UV set. Keep textures that use the same set.
            const size_t slot = size_t(&sampler - material.samplers.data());
            return std::none_of(material.stages.begin(), material.stages.end(), [&](const auto& stage) {
                return stage.sampler == slot && stage.uvSet != material.uvSet;
            });
        };
        const auto emissive = std::find_if(material.samplers.begin(), material.samplers.end(), isEmission);
        const bool baseEmits = emissive != material.samplers.end() && emissive->crc == material.textureCRC;
        const bool additive = !material.stages.empty() &&
            material.stages.front().blendMode == CMChunkMaterialInfo::Stage::kAdd;
        if (texture)
            if (auto image = LoadGlbTexture(package, *texture, material.name, i))
            {
                if (baseEmits && additive)
                {
                    auto rgba = BUPng::Decode(image->pngBytes);
                    bool hasAlpha = false;
                    for (size_t p = 3; p < rgba.rgba.size(); p += 4)
                        hasAlpha |= rgba.rgba[p] != 255;
                    // glTF uses alpha-over. Use brightness as coverage for opaque additive masks.
                    if (!hasAlpha)
                    {
                        for (size_t p = 0; p < rgba.rgba.size(); p += 4)
                            rgba.rgba[p + 3] = std::max({rgba.rgba[p], rgba.rgba[p + 1], rgba.rgba[p + 2]});
                        image->pngBytes = BUPng::EncodeRGBA8(rgba.rgba.data(), rgba.width, rgba.height);
                    }
                }
                textures.push_back(std::move(*image));
            }
        if (emissive != material.samplers.end() &&
            (baseEmits || (material.flags & CMChunkMaterialInfo::kFlagEmissive)))
            if (const auto glow = findTexture(emissive->crc))
                if (auto image = LoadGlbTexture(package, *glow, material.name + " emission", i))
                {
                    image->emissive = true;
                    textures.push_back(std::move(*image));
                }
    }
    ExportStaticSceneGlb(path, geometry, textures, meshes, nodes);
    return placed;
}
