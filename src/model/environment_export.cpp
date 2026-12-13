#include "model/environment_export.h"
#include "model/gltf_export.h"
#include "package/package_layout.h"
#include <cmath>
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
        const auto texture = RZTexture::FindHeader(package, material.textureCRC, header.GetLanguageMask(),
            header.GetQualityLevel());
        if (texture)
            if (auto image = LoadGlbTexture(package, *texture, material.name, i))
                textures.push_back(std::move(*image));
    }
    ExportStaticSceneGlb(path, geometry, textures, meshes, nodes);
    return placed;
}
