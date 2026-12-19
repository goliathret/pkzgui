#include "model/model_preview.h"
#include "model/gltf_export.h"
#include "platform/platform.h"
#include "render/gl.h"
#include "texture/texture.h"
#include "ui/widgets.h"
#include "Resource/RZTexture.h"
#include "BaseUtils/BUCRC.h"
#include "BaseUtils/BUPng.h"
#include "imgui.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iterator>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace
{
    constexpr float kMaxFrameWidth = 1920.0f;
    constexpr float kMaxFrameHeight = 1080.0f;
    constexpr float kMeshPalette[][3] = {
        {0.75f, 0.78f, 0.82f}, {0.85f, 0.55f, 0.45f}, {0.45f, 0.70f, 0.55f},
        {0.55f, 0.60f, 0.85f}, {0.80f, 0.70f, 0.40f}, {0.70f, 0.50f, 0.70f},
    };

    // The game draws nothing for a material whose first stage colour is fully transparent while its alpha test
    // discards alpha 0 until a material animation or game logic raises it: 18 of BaseGameplay's 248 drawn materials
    // (SpiderMan2099's folded wings and VFX_S9BaseMat shell, "invisiblePlane", the "*_Off" holograms, fading glows).
    bool DrawsNothingAtRest(const CMChunkMaterialInfo& material)
    {
        return material.source && !material.source->isLittleEndian && !material.stages.empty() &&
            material.stages[0].color[3] <= 0.0f && material.header.alphaRef > 0;
    }

    void WriteBytesBE(uint8_t* p, const void* src, size_t size, bool littleEndian)
    {
        std::memcpy(p, src, size);
        if (!littleEndian)
            CMChunk::ByteSwap(p, size);
    }

    void WriteU16At(std::vector<uint8_t>& buf, size_t at, uint16_t value, bool littleEndian)
    {
        if (at + 2 > buf.size())
            buf.resize(at + 2);
        WriteBytesBE(buf.data() + at, &value, 2, littleEndian);
    }

    void WriteU32At(std::vector<uint8_t>& buf, size_t at, uint32_t value, bool littleEndian)
    {
        if (at + 4 > buf.size())
            buf.resize(at + 4);
        WriteBytesBE(buf.data() + at, &value, 4, littleEndian);
    }

    void WriteF32At(std::vector<uint8_t>& buf, size_t at, float value, bool littleEndian)
    {
        if (at + 4 > buf.size())
            buf.resize(at + 4);
        WriteBytesBE(buf.data() + at, &value, 4, littleEndian);
    }

    uint32_t PackSignedBits(float value, int width, float scale)
    {
        const int maxPos = (1 << (width - 1)) - 1;
        int quantized = int(std::lround(std::clamp(value, -1.0f, 1.0f) * scale));
        quantized = std::clamp(quantized, -maxPos - 1, maxPos);
        if (quantized < 0)
            quantized += 1 << width;
        return uint32_t(quantized) & ((1u << width) - 1u);
    }

    uint32_t PackNormal101111(float nx, float ny, float nz)
    {
        const uint32_t x = PackSignedBits(nx, 11, 1024.0f);
        const uint32_t y = PackSignedBits(ny, 11, 1024.0f);
        const uint32_t z = PackSignedBits(nz, 10, 512.0f);
        return x | (y << 11) | (z << 22);
    }

    struct ObjMesh
    {
        std::string name;
        std::string material;
        std::vector<float> positions;
        std::vector<float> normals;
        std::vector<float> texcoords;
        std::vector<uint32_t> indices;
    };

    struct ObjData
    {
        std::vector<float> positions;
        std::vector<float> normals;
        std::vector<float> texcoords;
        std::vector<ObjMesh> meshes;
    };

    int ParseObjIndex(const std::string& token, int count)
    {
        if (token.empty() || count <= 0)
            return -1;
        const size_t slash = token.find('/');
        const std::string head = slash == std::string::npos ? token : token.substr(0, slash);
        if (head.empty())
            return -1;
        int value = std::stoi(head);
        if (value < 0)
            value = count + value + 1;
        if (value < 1 || value > count)
            throw std::runtime_error("OBJ index out of range");
        return value - 1;
    }

    void ParseObjFaceCorner(const std::string& token, int vCount, int vtCount, int vnCount,
        int& vi, int& ti, int& ni)
    {
        vi = ti = ni = -1;
        if (token.empty())
            return;
        size_t a = 0;
        size_t b = token.find('/');
        const std::string vPart = token.substr(0, b);
        vi = ParseObjIndex(vPart, vCount);
        if (b == std::string::npos)
            return;
        a = b + 1;
        b = token.find('/', a);
        const std::string vtPart = token.substr(a, b == std::string::npos ? std::string::npos : b - a);
        if (!vtPart.empty())
            ti = ParseObjIndex(vtPart, vtCount);
        if (b == std::string::npos)
            return;
        const std::string vnPart = token.substr(b + 1);
        if (!vnPart.empty())
            ni = ParseObjIndex(vnPart, vnCount);
    }

    ObjData ParseObj(const std::string& text)
    {
        ObjData data;
        ObjMesh current;
        current.name = "mesh_0";
        bool meshStarted = false;
        std::string material;

        std::istringstream stream(text);
        std::string line;
        while (std::getline(stream, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            size_t i = 0;
            while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
                ++i;
            if (i >= line.size() || line[i] == '#')
                continue;
            std::istringstream ls(line.substr(i));
            std::string tag;
            ls >> tag;
            if (tag == "v")
            {
                float x = 0, y = 0, z = 0;
                ls >> x >> y >> z;
                data.positions.insert(data.positions.end(), {x, y, z});
            }
            else if (tag == "vn")
            {
                float x = 0, y = 0, z = 0;
                ls >> x >> y >> z;
                data.normals.insert(data.normals.end(), {x, y, z});
            }
            else if (tag == "vt")
            {
                float u = 0, t = 0;
                ls >> u >> t;
                data.texcoords.insert(data.texcoords.end(), {u, t});
            }
            else if (tag == "o" || tag == "g")
            {
                if (meshStarted && !current.indices.empty())
                    data.meshes.push_back(std::move(current));
                current = ObjMesh{};
                current.material = material;
                std::string rest;
                std::getline(ls, rest);
                size_t s = 0;
                while (s < rest.size() && std::isspace(static_cast<unsigned char>(rest[s])))
                    ++s;
                current.name = s < rest.size() ? rest.substr(s) : (tag + "_" + std::to_string(data.meshes.size()));
                meshStarted = true;
            }
            else if (tag == "usemtl")
            {
                ls >> material;
                if (!meshStarted)
                {
                    current.material = material;
                }
                else if (!current.indices.empty())
                {
                    data.meshes.push_back(std::move(current));
                    current = ObjMesh{};
                    current.name = "mesh_" + std::to_string(data.meshes.size());
                    current.material = material;
                }
                else
                    current.material = material;
            }
            else if (tag == "f")
            {
                meshStarted = true;
                const int vCount = int(data.positions.size() / 3);
                const int vtCount = int(data.texcoords.size() / 2);
                const int vnCount = int(data.normals.size() / 3);
                std::vector<int> vis, tis, nis;
                std::string corner;
                while (ls >> corner)
                {
                    int vi = -1, ti = -1, ni = -1;
                    ParseObjFaceCorner(corner, vCount, vtCount, vnCount, vi, ti, ni);
                    if (vi < 0)
                        throw std::runtime_error("OBJ face is missing a vertex index");
                    vis.push_back(vi);
                    tis.push_back(ti);
                    nis.push_back(ni);
                }
                if (vis.size() < 3)
                    throw std::runtime_error("OBJ face has fewer than 3 corners");
                for (size_t t = 1; t + 1 < vis.size(); ++t)
                {
                    const int corners[3] = {vis[0], vis[t], vis[t + 1]};
                    const int tc[3] = {tis[0], tis[t], tis[t + 1]};
                    const int nc[3] = {nis[0], nis[t], nis[t + 1]};
                    for (int c = 0; c < 3; ++c)
                    {
                        const uint32_t local = uint32_t(current.positions.size() / 3);
                        current.positions.insert(current.positions.end(), {
                            data.positions[size_t(corners[c]) * 3 + 0],
                            data.positions[size_t(corners[c]) * 3 + 1],
                            data.positions[size_t(corners[c]) * 3 + 2]});
                        if (nc[c] >= 0)
                            current.normals.insert(current.normals.end(), {
                            data.normals[size_t(nc[c]) * 3 + 0],
                            data.normals[size_t(nc[c]) * 3 + 1],
                            data.normals[size_t(nc[c]) * 3 + 2]});
                        else
                            current.normals.insert(current.normals.end(), {0.0f, 1.0f, 0.0f});
                        if (tc[c] >= 0)
                            current.texcoords.insert(current.texcoords.end(), {
                            data.texcoords[size_t(tc[c]) * 2 + 0],
                            data.texcoords[size_t(tc[c]) * 2 + 1]});
                        else
                            current.texcoords.insert(current.texcoords.end(), {0.0f, 0.0f});
                        current.indices.push_back(local);
                    }
                }
            }
        }
        if (meshStarted || !current.indices.empty())
            data.meshes.push_back(std::move(current));
        if (data.meshes.empty())
            throw std::runtime_error("OBJ contains no faces");
        return data;
    }

    struct MeshLayout
    {
        int position = 0;
        int normal = -1;
        int uv = -1;
        uint32_t normalType = CMChunkMaterialInfo::VertexElement::kFormat_10_11_11;
        uint32_t uvType = CMChunkMaterialInfo::VertexElement::kFormat_16_16 |
            CMChunkMaterialInfo::VertexElement::kSigned | CMChunkMaterialInfo::VertexElement::kInteger;
        bool integerUV = false;
    };

    MeshLayout ResolveLayout(const CMChunkMaterialInfo& material, uint32_t vertexFormat, uint32_t stride)
    {
        using VE = CMChunkMaterialInfo::VertexElement;
        MeshLayout layout;
        if (const auto* declaration = material.FindDeclaration(vertexFormat))
        {
            bool hasPosition = false;
            for (const auto& element : declaration->elements)
            {
                if (element.stream != 0)
                    continue;
                if (element.usage == VE::kUsagePosition && element.index == 0)
                {
                    layout.position = element.offset;
                    hasPosition = true;
                }
                if (element.usage == VE::kUsageNormal && element.index == 0)
                {
                    layout.normal = element.offset;
                    layout.normalType = element.type;
                }
                if (element.usage == VE::kUsageTexCoord && element.index == material.uvSet)
                {
                    layout.uv = element.offset;
                    layout.uvType = element.type;
                }
            }
            if (!hasPosition)
                throw std::runtime_error("Material vertex declaration has no position");
        }
        else
        {
            int offset = 12;
            if (vertexFormat & 0x0002)
            {
                layout.normal = offset;
                offset += 4;
            }
            for (uint32_t flag : {0x0004u, 0x0008u, 0x0010u})
                if (vertexFormat & flag)
                    offset += 4;
            if ((vertexFormat >> 5) & 15)
                layout.uv = offset;
        }
        const uint32_t uvFormat = layout.uvType & VE::kFormatMask;
        layout.integerUV = layout.uv >= 0 && uvFormat == VE::kFormat_16_16 &&
            (layout.uvType & VE::kInteger) != 0;
        if (size_t(layout.position) + 12 > stride)
            throw std::runtime_error("Invalid position offset for mesh stride");
        return layout;
    }

    void EncodeVertex(std::vector<uint8_t>& buffer, size_t vertexBase, uint32_t stride, const MeshLayout& layout,
        float px, float py, float pz, float nx, float ny, float nz, float u, float v, bool littleEndian)
    {
        using VE = CMChunkMaterialInfo::VertexElement;
        if (vertexBase + stride > buffer.size())
            buffer.resize(vertexBase + stride, 0);
        WriteF32At(buffer, vertexBase + size_t(layout.position), px, littleEndian);
        WriteF32At(buffer, vertexBase + size_t(layout.position) + 4, py, littleEndian);
        WriteF32At(buffer, vertexBase + size_t(layout.position) + 8, pz, littleEndian);
        if (layout.normal >= 0)
        {
            const uint32_t normalFormat = layout.normalType & VE::kFormatMask;
            if (normalFormat == VE::kFormat_10_11_11)
                WriteU32At(buffer, vertexBase + size_t(layout.normal), PackNormal101111(nx, ny, nz), littleEndian);
            else if (normalFormat == VE::kFormat_32_32_32_FLOAT)
            {
                WriteF32At(buffer, vertexBase + size_t(layout.normal), nx, littleEndian);
                WriteF32At(buffer, vertexBase + size_t(layout.normal) + 4, ny, littleEndian);
                WriteF32At(buffer, vertexBase + size_t(layout.normal) + 8, nz, littleEndian);
            }
        }
        if (layout.uv >= 0)
        {
            const uint32_t uvFormat = layout.uvType & VE::kFormatMask;
            const bool uvSigned = (layout.uvType & VE::kSigned) != 0;
            const bool uvInteger = (layout.uvType & VE::kInteger) != 0;
            if (uvFormat == VE::kFormat_16_16)
            {
                auto pack = [&](float value) -> uint16_t {
                    if (uvInteger)
                    {
                        const int quantized = int(std::lround(value));
                        if (uvSigned)
                            return uint16_t(int16_t(std::clamp(quantized, -32768, 32767)));
                        return uint16_t(std::clamp(quantized, 0, 65535));
                    }
                    if (uvSigned)
                    {
                        const float clamped = std::clamp(value, -1.0f, 1.0f);
                        return uint16_t(int16_t(std::lround(clamped * 32767.0f)));
                    }
                    const float clamped = std::clamp(value, 0.0f, 1.0f);
                    return uint16_t(std::lround(clamped * 65535.0f));
                    };
                WriteU16At(buffer, vertexBase + size_t(layout.uv), pack(u), littleEndian);
                WriteU16At(buffer, vertexBase + size_t(layout.uv) + 2, pack(v), littleEndian);
            }
            else if (uvFormat == VE::kFormat_32_32_FLOAT)
            {
                WriteF32At(buffer, vertexBase + size_t(layout.uv), u, littleEndian);
                WriteF32At(buffer, vertexBase + size_t(layout.uv) + 4, v, littleEndian);
            }
        }
    }

    uint32_t ReadU32Chunk(const CMChunk& chunk, size_t offset)
    {
        size_t at = offset;
        return chunk.Read<uint32_t>(at);
    }

    void WriteU32Chunk(CMChunk& chunk, size_t offset, uint32_t value)
    {
        if (chunk.data.size() < offset + 4)
            throw std::runtime_error("Mesh descriptor is truncated");
        WriteBytesBE(chunk.data.data() + offset, &value, 4, chunk.isLittleEndian);
    }
}

ModelPreview::~ModelPreview()
{
    Clear();
}

void ModelPreview::Update(const PackageSession& session, bool viewingTexture,
                          const std::vector<const PKPackage*>& packages)
{
    editSession = const_cast<PackageSession*>(&session);
    const SelectionKey key = SelectionKey::Of(session);
    if (viewingTexture && active && key.package == shown.package)
    {
        browsingTexture = true;
        return;
    }
    const bool returning = std::exchange(browsingTexture, false);
    if (key == shown && (loadedDependencies == packages || !animationHierarchyCRC || error.empty()))
    {
        if (loadedDependencies != packages)
        {
            loadedDependencies = packages;
            if (!materials.empty())
                if (const auto owner = session.SelectedResource())
                    ResolveTextures(*key.package, *owner);
        }
        return;
    }
    loadedDependencies = packages;
    hiddenEdits.erase(std::remove_if(hiddenEdits.begin(), hiddenEdits.end(),
                          [&](const HiddenMaterialEdit& edit) { return edit.package != key.package; }),
        hiddenEdits.end());
    bool sameModel = key.SameChunk(shown);
    if (returning && !sameModel && key.package && key.package == shown.package && shown.chunk)
    {
        const auto source = CMChunkResourceHeader::FindOwner(*key.package, *shown.chunk);
        const auto destination = session.SelectedResource();
        sameModel = source && destination && source->IsSameResource(*destination);
        if (sameModel && key.revision == shown.revision)
        {
            shown = key;
            if (!materials.empty())
                ResolveTextures(*key.package, *destination);
            return;
        }
    }
    const int previousMaterial = selectedMaterial;
    const size_t previousPart = environmentPart;
    std::vector<std::vector<TextureLayer>> previousLayers;
    for (MaterialState& material : materials)
        previousLayers.push_back(std::move(material.layers));
    Clear();
    shown = key;
    if (!key.package || !key.chunk)
        return;

    try
    {
        const auto resource = session.SelectedResource();
        if (!resource)
            return;
        const uint32_t type = resource->GetResourceType();
        if (type != kCMResourceType_Geometry && type != kCMResourceType_Hierarchy &&
            type != kCMResourceType_HAnim && !RZEnvironment::IsEnvironment(*resource))
            return;
        active = true;
        name = resource->GetName();
        if (type == kCMResourceType_HAnim)
        {
            LoadAnimationPreview(*key.package, *resource);
            return;
        }
        if (type == kCMResourceType_Geometry)
            shownGeometry = *resource;
        if (type == kCMResourceType_Hierarchy)
        {
            LoadHierarchy(*key.package, *resource);
            Log("Hierarchy " + name + ": " + std::to_string(boneCount) + " bones.");
        }
        else
        {
            Load(*key.package, *resource);
            if (sameModel)
            {
                if (environment)
                    SelectEnvironmentPart(previousPart);
                selectedMaterial = std::clamp(previousMaterial, 0, std::max(0, int(materials.size()) - 1));
                if (previousLayers.size() == materials.size())
                    for (size_t i = 0; i < materials.size(); ++i)
                        materials[i].layers = std::move(previousLayers[i]);
            }
            Log("Model " + name + ": " + std::to_string(geometry.meshes.size()) + " meshes, " +
                std::to_string(vertexCount) + " vertices, " + std::to_string(triangleCount) +
                " triangles (static preview).");
        }
        frameOnDraw = !sameModel;
        if (!environment)
            InitializeAnimations(*key.package, *resource);
    }
    catch (const std::exception& ex)
    {
        geometry = RZGeometry();
        materials.clear();
        vertexCount = triangleCount = 0;
        bonePositions.clear();
        boneParents.clear();
        boneNames.clear();
        boneCount = 0;
        isHierarchy = false;
        active = true;
        error = ex.what();
        Log("Preview " + name + ": " + error);
    }
}

void ModelPreview::Load(const PKPackage& package, const CMChunkResourceHeader& resource)
{
    if (RZEnvironment::IsEnvironment(resource))
    {
        environment = RZEnvironment::Load(package, resource);
        environmentPart = 0;
        while (environmentPart < environment->parts.size() &&
               environment->parts[environmentPart].primitives.empty())
            ++environmentPart;
        geometry = environment->Geometry(environmentPart);
        name = geometry.name;
    }
    else
        geometry = RZGeometry::Load(package, resource);
    size_t bytes = 0;
    for (const RZGeometry::Mesh& mesh : geometry.meshes)
    {
        bytes += mesh.ByteSize();
        vertexCount += mesh.VertexCount();
        triangleCount += mesh.TriangleCount();
    }
    if (bytes > kGeometryBudget)
        throw std::runtime_error("Model exceeds the 128 MiB preview budget.");

    materials.resize(geometry.materials.size());
    ResolveTextures(package, resource);
    if (environment && !geometry.meshes.empty())
        selectedMaterial = int(geometry.meshes[0].material);
    frameOnDraw = true;
}

bool ModelPreview::HasMissingBaseTextures() const
{
    return error.empty() && std::any_of(geometry.meshes.begin(), geometry.meshes.end(), [&](const auto& mesh) {
        if (!mesh.hasUV || mesh.material >= materials.size())
            return false;
        const auto& material = materials[mesh.material];
        const auto& info = geometry.materials[mesh.material];
        return info.textureCRC && info.textureCRC != UINT32_MAX && !material.packageTexture &&
            !(material.useRetexture && material.retexture.id);
    });
}

std::vector<ResourceReference> ModelPreview::TextureReferences() const
{
    std::vector<ResourceReference> references;
    for (const auto& material : geometry.materials)
    {
        references.push_back({kCMResourceType_Texture, material.textureCRC});
        for (const auto& sampler : material.samplers)
            references.push_back({kCMResourceType_Texture, sampler.crc});
    }
    return references;
}

void ModelPreview::ResolveTextures(const PKPackage& package, const CMChunkResourceHeader& resource)
{
    textureTargets = ResolveResources(package, loadedDependencies, TextureReferences(), &resource);
    for (size_t i = 0; i < materials.size(); ++i)
    {
        auto& material = materials[i];
        const auto* target = TextureLocation(geometry.materials[i].textureCRC);
        const auto* source = target ? target->package : nullptr;
        const auto header = target ? std::optional<CMChunkResourceHeader>(*target->header) : std::nullopt;
        if (material.texturePackage == source && (!header || (material.packageTexture && material.packageTexture->IsSameResource(*header))))
            continue;
        material.texturePackage = source;
        material.packageTexture = header;
        renderer.DeleteTexture(material.texture);
        material.textureRequested = false;
        InvalidateLayerBase(i);
    }
}

const CMChunk* ModelPreview::TextureTarget(uint32_t samplerCRC) const
{
    const auto* location = TextureLocation(samplerCRC);
    return location && location->package == shown.package ? location->chunk : nullptr;
}

const ResourceLocation* ModelPreview::TextureLocation(uint32_t samplerCRC) const
{
    const auto found = textureTargets.find(ResourceReference{kCMResourceType_Texture, samplerCRC}.Key());
    return found != textureTargets.end() && found->second ? &found->second : nullptr;
}

ResourceLocation ModelPreview::TakeTextureLink(const PackageSession& session)
{
    const auto target = std::exchange(textureLink, {});
    return SelectionKey::Of(session) == shown ? target : ResourceLocation{};
}

void ModelPreview::SelectEnvironmentPart(size_t part)
{
    if (!environment)
        throw std::runtime_error("Select an environment first.");
    auto candidate = environment->Geometry(part);
    renderer.Release();
    geometry = std::move(candidate);
    environmentPart = part;
    name = geometry.name;
    selectedMaterial = int(geometry.meshes[0].material);
    vertexCount = triangleCount = 0;
    for (const auto& mesh : geometry.meshes)
    {
        vertexCount += mesh.VertexCount();
        triangleCount += mesh.TriangleCount();
    }
    frameOnDraw = true;
    renderDirty = true;
}

void ModelPreview::SelectMaterial(size_t material)
{
    if (material >= materials.size())
        throw std::runtime_error("Material link is out of range.");
    selectedMaterial = int(material);
    selectedLayer = -1;
}

void ModelPreview::LoadHierarchy(const PKPackage& package, const CMChunkResourceHeader& resource)
{
    LoadHierarchyPose(RZHierarchy::Load(package, resource));
}

void ModelPreview::LoadAnimationPreview(const PKPackage& package, const CMChunkResourceHeader& resource)
{
    const auto* chunk = package.FindChunkIf([&](const CMChunk& node) {
        const auto* raw = node.GetMaskedID() == GenSub_Resource ? node.FindChild(GenSub_ResourceHeader) : nullptr;
        return raw && CMChunkResourceHeader(*raw).IsSameResource(resource);
    });
    if (!chunk)
        throw std::runtime_error("Animation resource header could not be found.");
    auto clip = RZHAnim::Load(package, *chunk, RZHAnim::LoadMode::Metadata);
    animationHierarchyCRC = clip.info.hierarchyCRC;
    if (clip.IsAdditive())
        throw std::runtime_error("This additive animation requires a base pose.");
    const ResourceReference rig{kCMResourceType_Hierarchy, animationHierarchyCRC};
    const auto matches = ResolveResources(package, loadedDependencies, {rig}, &resource);
    const auto match = matches.find(rig.Key());
    if (match == matches.end() || !match->second)
        throw std::runtime_error("Load the package containing this animation’s hierarchy to play it.");
    animationSkeleton = RZHierarchy::Load(*match->second.package, CMChunkResourceHeader(*match->second.header));
    const auto mapped = clip.Map(*animationSkeleton);
    if (mapped.empty() || std::any_of(mapped.begin(), mapped.end(), [](int bone) { return bone < 0; }))
        throw std::runtime_error("This animation’s tracks do not match the loaded hierarchy.");
    LoadHierarchyPose(*animationSkeleton);
    animationChoices.push_back({std::move(clip), chunk, &package});
    SelectAnimation(0);
}

void ModelPreview::LoadHierarchyPose(const RZHierarchy& skeleton)
{
    std::vector<CMTransforms> bind;
    for (const auto& bone : skeleton.bones)
        bind.push_back(bone.bind);
    const auto world = skeleton.WorldPose(bind);
    for (size_t i = 0; i < world.size(); ++i)
    {
        const auto& matrix = world[i];
        const BUVector3 position(matrix.m[3][0], matrix.m[3][1], matrix.m[3][2]);
        bonePositions.push_back(position);
        boneParents.push_back(skeleton.bones[i].parent);
        boneNames.push_back(skeleton.bones[i].name);
    }
    isHierarchy = true;
    boneCount = world.size();
    frameOnDraw = true;
}

void ModelPreview::Clear()
{
    for (MaterialState& material : materials)
    {
        renderer.DeleteTexture(material.texture);
        renderer.DeleteTexture(material.retexture);
        renderer.DeleteTexture(material.composite);
    }
    renderer.Release();
    materials.clear();
    geometry = RZGeometry();
    bonePositions.clear();
    boneParents.clear();
    boneNames.clear();
    boneCount = 0;
    isHierarchy = false;
    animationHierarchyCRC = 0;
    animationPlaying = false;
    animationTime = 0;
    selectedAnimation = -1;
    animationClip.reset();
    animationChoices.clear();
    animationRigs.clear();
    rigSources.clear();
    selectedRig = -1;
    animationPlacement = BUMatrix{};
    animationSkeleton.reset();
    animationSkin.reset();
    bindGeometry.reset();
    skinSummary.reset();
    selectedBone = -1;
    vertexColorsDirty = true;
    shown = {};
    browsingTexture = false;
    textureTargets.clear();
    textureLink = {};
    shownGeometry.reset();
    environment.reset();
    environmentPart = 0;
    active = false;
    name.clear();
    error.clear();
    vertexCount = triangleCount = 0;
    selectedMaterial = 0;
    cameraDragButton = -1;
    frameOnDraw = true;
    renderDirty = true;
}

void ModelPreview::Draw()
{
    SelectableText("##Model name", name);
    if (!error.empty())
    {
        ImGui::TextDisabled("Preview unavailable. See Debug log.");
        return;
    }
    try { AdvanceAnimation(ImGui::GetIO().DeltaTime); }
    catch (const std::exception& ex)
    {
        animationPlaying = false;
        Log("Animation: " + std::string(ex.what()));
    }
    const ImVec2 available = ImGui::GetContentRegionAvail();
    if (available.x < 32 || available.y < 32)
        return;

    cameraViewport = BUVector2(available.x, available.y);

    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    const float pixelWidth = available.x * scale.x;
    const float pixelHeight = available.y * scale.y;
    const float fit = std::min({1.0f, kMaxFrameWidth / pixelWidth, kMaxFrameHeight / pixelHeight});
    const int frameWidth = std::max(1, static_cast<int>(pixelWidth * fit));
    const int frameHeight = std::max(1, static_cast<int>(pixelHeight * fit));

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->ChannelsSplit(2);
    drawList->ChannelsSetCurrent(1);
    const bool overlayHasInput = DrawOverlay(origin, available);
    if (frameOnDraw)
        FrameCamera();
    ImGui::SetCursorScreenPos(origin);
    ImGui::InvisibleButton("##modelview", available,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle |
                               ImGuiButtonFlags_MouseButtonRight);
    HandleCameraInput(origin, overlayHasInput);

    try
    {
        if (renderDirty || !renderer.HasFrame(frameWidth, frameHeight))
        {
            RenderFrame(frameWidth, frameHeight);
            renderDirty = false;
        }
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
        Log("Render error: " + error);
        drawList->ChannelsMerge();
        return;
    }

    drawList->ChannelsSetCurrent(0);
    drawList->AddImage(static_cast<ImTextureID>(renderer.FrameTexture()), origin,
        ImVec2(origin.x + available.x, origin.y + available.y), ImVec2(0, 1), ImVec2(1, 0));

    if ((isHierarchy || showSkeleton) && !bonePositions.empty() && ImGui::IsItemHovered())
    {
        const ImGuiIO& io = ImGui::GetIO();
        const int bone = BoneAt(origin, available, io.MousePos);
        if (bone >= 0)
        {
            ImGui::SetTooltip("%s", BoneLabel(size_t(bone)).c_str());
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < 16.0f)
                SelectBone(bone);
        }
    }

    drawList->ChannelsMerge();
}

std::vector<std::string> ModelPreview::TakeLogMessages()
{
    return std::exchange(logMessages, {});
}

void ModelPreview::SetTextured(bool enabled)
{
    textured = enabled;
    renderDirty = true;
}

void ModelPreview::LoadRetexture(size_t index, const std::string& path)
{
    if (index >= materials.size())
        throw std::runtime_error("Select a material first.");
    const auto bytes = ReadFile(std::filesystem::u8path(path));
    const auto image = DecodeTextureImage(bytes);
    MaterialState& material = materials[index];
    ModelRenderer::Texture texture = renderer.UploadTexture(image.rgba, image.width, image.height);
    renderer.DeleteTexture(material.retexture);
    material.retexture = texture;
    material.retexturePath = path;
    material.retextureCRC = BUCRC().GenerateRaw(bytes.data(), bytes.size());
    material.useRetexture = true;
    InvalidateLayerBase(index);
    Log("Texture preview for " + geometry.materials[index].name + ": " + path + " (package unchanged).");
    SetTextured(true);
}

void ModelPreview::UsePackageTexture(size_t index)
{
    if (index >= materials.size())
        return;
    materials[index].useRetexture = false;
    InvalidateLayerBase(index);
    Log("Using package texture for " + geometry.materials[index].name + ".");
    SetTextured(true);
}

void ModelPreview::UseRetexture(size_t index)
{
    if (index >= materials.size() || !materials[index].retexture.id)
        throw std::runtime_error("Load a retexture image first.");
    materials[index].useRetexture = true;
    InvalidateLayerBase(index);
    Log("Using retexture for " + geometry.materials[index].name + ".");
    SetTextured(true);
}

void ModelPreview::ClearRetexture(size_t index)
{
    if (index >= materials.size())
        return;
    renderer.DeleteTexture(materials[index].retexture);
    materials[index].retexturePath.clear();
    UsePackageTexture(index);
}

void ModelPreview::ApplyRetexture(PackageSession& session, size_t index)
{
    if (SelectionKey::Of(session) != shown || index >= materials.size() ||
        !materials[index].packageTexture || materials[index].texturePackage != shown.package)
        throw std::runtime_error("Select a material with a texture in this package first.");
    const MaterialState& material = materials[index];
    if (material.retexturePath.empty())
        throw std::runtime_error("Load a retexture image first.");
    const auto bytes = ReadFile(std::filesystem::u8path(material.retexturePath));
    if (BUCRC().GenerateRaw(bytes.data(), bytes.size()) != material.retextureCRC)
        throw std::runtime_error("Retexture changed on disk. Reload it to preview it before applying.");

    const CMChunkResourceHeader header = *material.packageTexture;
    const RZTexture texture = RZTexture::Load(*shown.package, header);
    const auto image = DecodeTextureImage(bytes);
    const bool nativeSize = texture.desc.Is2D() && (image.width > texture.desc.width ||
        image.height > texture.desc.height || BUDds::ReadU32LE(bytes.data()) == BUDds::FourCC('D', 'D', 'S', ' '));
    ReplaceTexture(session, header, material.retexturePath, nativeSize ? image.width : texture.PreviewWidth(),
        nativeSize ? image.height : texture.desc.height);
    renderDirty = true;
}

void ModelPreview::SwapMaterials(PackageSession& session, size_t first, size_t second)
{
    if (!shownGeometry || SelectionKey::Of(session) != shown || first >= materials.size() || second >= materials.size())
        throw std::runtime_error("Select two materials on the current model.");
    if (first == second)
        return;

    const auto* library = RZGeometry::FindResource(*session.package, *shownGeometry);
    const auto* post = session.package->FindRootAtOffset(shownGeometry->GetDataOffset());
    struct Assignment { CMChunk* chunk; size_t offset; uint32_t value; bool byte; };
    std::vector<Assignment> changes;
    auto collect = [&](const CMChunk& chunk) {
        if (chunk.GetMaskedID() != Geo_GeomMesh)
            return;
        constexpr size_t descriptorSize = PKZFormat::kMeshDescriptorSize;
        if (chunk.data.size() < descriptorSize)
            throw std::runtime_error("Mesh material descriptor is truncated.");
        size_t at = 0;
        const uint32_t word = chunk.Read<uint32_t>(at);
        const bool list = PKZFormat::HasMeshMaterialList(chunk.version, chunk.isLittleEndian);
        const size_t count = list ? word : 1;
        if (list && (!count || count > chunk.data.size() - descriptorSize))
            throw std::runtime_error("Invalid mesh material list.");
        for (size_t i = 0; i < count; ++i)
        {
            const size_t offset = list ? descriptorSize + i : 0;
            const uint32_t material = list ? chunk.data[offset] : word;
            if (material != first && material != second)
                continue;
            const size_t replacement = material == first ? second : first;
            if (list && replacement > UINT8_MAX)
                throw std::runtime_error("Material index exceeds the mesh's byte-sized slot.");
            changes.push_back({const_cast<CMChunk*>(&chunk), offset, uint32_t(replacement), list});
        }
    };
    if (library)
        library->ForEachDescendant(collect);
    if (post && post != library && post->GetMaskedID() == Gen_PostLoadData && shownGeometry->GetDataOffset())
        post->ForEachDescendant(collect);
    if (changes.empty())
        throw std::runtime_error("No mesh uses either material.");
    for (const auto& change : changes)
    {
        if (change.byte)
            change.chunk->data[change.offset] = uint8_t(change.value);
        else
            WriteU32Chunk(*change.chunk, change.offset, change.value);
    }
    for (auto& edit : hiddenEdits)
        if (edit.package == shown.package && edit.resource.IsSameResource(*shownGeometry))
        {
            if (edit.hidden.material == first)
                edit.hidden.material = uint32_t(second);
            else if (edit.hidden.material == second)
                edit.hidden.material = uint32_t(first);
        }
    session.MarkEdited("Swapped mesh assignments for " + geometry.materials[first].name + " and " +
        geometry.materials[second].name + ".", *shownGeometry);
}

void ModelPreview::ApplyMaterialFlags(PackageSession& session, size_t index, uint32_t flags)
{
    if (!session.package || !SelectionKey::Of(session).SameChunk(shown))
        throw std::runtime_error("Select the model material in this package first.");
    if (index >= geometry.materials.size())
        throw std::runtime_error("Select a material first.");

    const auto* materialSource = geometry.materials[index].source;
    if (materialSource && (materialSource->isLittleEndian || materialSource->version != CMChunkMaterialInfo::kVersionEOT))
        throw std::runtime_error("Material flag editing is available for Edge of Time Xbox 360 materials.");

    const auto resource = session.SelectedResource();
    if (!resource || (resource->GetResourceType() != kCMResourceType_Geometry &&
                      resource->GetResourceType() != kCMResourceType_Environment))
        throw std::runtime_error("Select a geometry or environment resource to edit its materials.");

    auto matchesResource = [&](CMChunk& chunk) -> bool {
        const uint32_t id = chunk.GetMaskedID();
        if ((id != GenSub_Resource && id != Gen_PostLoadData) ||
            (!chunk.FindChild(Geo_Geometry) && !chunk.FindChild(Env_Render)))
            return false;
        const CMChunk* headerChunk = chunk.FindChild(GenSub_ResourceHeader);
        if (!headerChunk)
            return false;
        const CMChunkResourceHeader candidate(*headerChunk);
        return candidate.IsSameResource(*resource);
        };

    CMChunk* resourceChunk = nullptr;
    for (CMChunk& root : session.package->rootChunks)
    {
        if (matchesResource(root))
        {
            resourceChunk = &root;
            break;
        }
        std::function<CMChunk*(CMChunk&)> findDesc = [&](CMChunk& node) -> CMChunk* {
            for (CMChunk& child : node.children)
            {
                if (matchesResource(child))
                    return &child;
                if (CMChunk* found = findDesc(child))
                    return found;
            }
            return nullptr;
            };
        resourceChunk = findDesc(root);
        if (resourceChunk)
            break;
    }
    if (!resourceChunk)
        throw std::runtime_error("Could not locate the geometry resource chunk for this model.");

    std::vector<CMChunk*> materialChunks;
    std::function<void(CMChunk&)> collect = [&](CMChunk& node) {
        for (CMChunk& child : node.children)
        {
            if (child.GetMaskedID() == Geo_MaterialInfo)
                materialChunks.push_back(&child);
            collect(child);
        }
        };
    collect(*resourceChunk);

    if (index >= materialChunks.size())
        throw std::runtime_error("Material index does not match any Geo_MaterialInfo chunk.");

    CMChunk& matChunk = *materialChunks[index];
    constexpr size_t kFlagsOffset = 32;
    if (matChunk.data.size() < kFlagsOffset + 4)
        throw std::runtime_error("Material chunk is too small to contain materialFlags.");

    uint8_t* p = matChunk.data.data() + kFlagsOffset;
    if (matChunk.isLittleEndian)
    {
        p[0] = uint8_t(flags);
        p[1] = uint8_t(flags >> 8);
        p[2] = uint8_t(flags >> 16);
        p[3] = uint8_t(flags >> 24);
    }
    else
    {
        p[0] = uint8_t(flags >> 24);
        p[1] = uint8_t(flags >> 16);
        p[2] = uint8_t(flags >> 8);
        p[3] = uint8_t(flags);
    }

    geometry.materials[index].flags = flags;

    session.MarkEdited("Material flags updated (CELLSHADING / RIM_LIGHTING). Save the package to write to disk.", *resource);
    Log("Material \"" + geometry.materials[index].name + "\" flags set to 0x" +
        ([&] {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%08X", flags);
            return std::string(buf);
            })());
}

size_t ModelPreview::MaterialMeshCount(size_t material) const
{
    return size_t(std::count_if(geometry.meshes.begin(), geometry.meshes.end(),
        [&](const RZGeometry::Mesh& mesh) { return mesh.material == material; }));
}

bool ModelPreview::MaterialHidden(size_t material) const
{
    return MaterialMeshCount(material) && std::all_of(geometry.meshes.begin(), geometry.meshes.end(),
        [&](const RZGeometry::Mesh& mesh) { return mesh.material != material || mesh.indices.empty(); });
}

const ModelPreview::HiddenMaterialEdit* ModelPreview::HiddenEdit(size_t material) const
{
    if (!shownGeometry)
        return nullptr;
    for (const HiddenMaterialEdit& edit : hiddenEdits)
        if (edit.package == shown.package && edit.hidden.material == material && edit.resource.IsSameResource(*shownGeometry))
            return &edit;
    return nullptr;
}

void ModelPreview::SetMaterialHidden(PackageSession& session, size_t index, bool hide)
{
    if (!session.package || !SelectionKey::Of(session).SameChunk(shown) || !shownGeometry)
        throw std::runtime_error("Select a model in this package first.");
    if (index >= geometry.materials.size())
        throw std::runtime_error("Select a material first.");
    if (hide == MaterialHidden(index))
        return;

    const std::string& materialName = geometry.materials[index].name;
    const CMChunkResourceHeader resource = *shownGeometry;
    if (hide)
    {
        auto hidden = RZGeometry::HideMaterial(*session.package, resource, uint32_t(index));
        hiddenEdits.push_back({session.package.get(), resource, std::move(hidden)});
        session.MarkEdited("Material \"" + materialName + "\" hidden in game. Save the package to write to disk.", resource);
        Log("Hid the meshes of material \"" + materialName + "\": their triangles now have zero area; meshes, "
            "material and counts are unchanged.");
        return;
    }
    const HiddenMaterialEdit* edit = HiddenEdit(index);
    if (!edit)
        throw std::runtime_error("This material was hidden before the package was opened, so its original "
                                 "triangles are not in the package. Open an unedited copy to get them back.");
    RZGeometry::UnhideMaterial(*session.package, resource, edit->hidden);
    hiddenEdits.erase(hiddenEdits.begin() + (edit - hiddenEdits.data()));
    session.MarkEdited("Material \"" + materialName + "\" shown again. Save the package to write to disk.", resource);
    Log("Restored the meshes of material \"" + materialName + "\".");
}

void ExportGeometryObj(const RZGeometry& geometry, const std::string& name, const std::string& path)
{
    if (geometry.meshes.empty())
        throw std::runtime_error("No meshes to export.");

    std::ostringstream out;
    out << "# pkzgui OBJ export\n";
    out << "# model " << name << "\n";
    out << "mtllib " << SanitizeFileName(name) << ".mtl\n";

    size_t vertexBase = 1;
    size_t uvBase = 1;
    size_t normalBase = 1;
    for (size_t mi = 0; mi < geometry.meshes.size(); ++mi)
    {
        const RZGeometry::Mesh& mesh = geometry.meshes[mi];
        const std::string matName = mesh.material < geometry.materials.size()
            ? geometry.materials[mesh.material].name
            : ("mat_" + std::to_string(mesh.material));
        out << "o mesh_" << mi << "\n";
        out << "usemtl " << matName << "\n";

        const size_t vertexCount = mesh.VertexCount();
        for (size_t v = 0; v < vertexCount; ++v)
        {
            out << "v " << mesh.positions[v * 3 + 0] << ' ' << mesh.positions[v * 3 + 1] << ' '
                << mesh.positions[v * 3 + 2] << '\n';
        }
        if (mesh.hasUV && mesh.texcoords.size() >= vertexCount * 2)
        {
            for (size_t v = 0; v < vertexCount; ++v)
                out << "vt " << mesh.texcoords[v * 2 + 0] << ' ' << mesh.texcoords[v * 2 + 1] << '\n';
        }
        if (mesh.normals.size() >= vertexCount * 3)
        {
            for (size_t v = 0; v < vertexCount; ++v)
                out << "vn " << mesh.normals[v * 3 + 0] << ' ' << mesh.normals[v * 3 + 1] << ' '
                << mesh.normals[v * 3 + 2] << '\n';
        }

        const bool writeUv = mesh.hasUV && mesh.texcoords.size() >= vertexCount * 2;
        const bool writeNormal = mesh.normals.size() >= vertexCount * 3;
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
        {
            out << "f";
            for (size_t c = 0; c < 3; ++c)
            {
                const size_t idx = mesh.indices[i + c];
                out << ' ' << (vertexBase + idx);
                if (writeUv || writeNormal)
                {
                    out << '/';
                    if (writeUv)
                        out << (uvBase + idx);
                    if (writeNormal)
                        out << '/' << (normalBase + idx);
                }
            }
            out << '\n';
        }

        vertexBase += vertexCount;
        if (writeUv)
            uvBase += vertexCount;
        if (writeNormal)
            normalBase += vertexCount;
    }

    const std::string text = out.str();
    WriteFile(std::filesystem::u8path(path), std::vector<uint8_t>(text.begin(), text.end()));
}

void ModelPreview::ExportGeometryObj(const std::string& path) const
{
    ::ExportGeometryObj(geometry, name, path);
}

void ModelPreview::ExportGeometryGlb(const std::string& path, bool includeAnimation) const
{
    if (geometry.meshes.empty() && !isHierarchy)
        throw std::runtime_error("No meshes to export.");

    // Prefer bind-pose geometry so the skin deforms correctly in the viewer.
    const RZGeometry& src = (bindGeometry && !bindGeometry->meshes.empty()) ? *bindGeometry : geometry;
    if (src.meshes.empty())
        throw std::runtime_error("No meshes to export.");

    std::vector<GlbTextureImage> images;
    if (shown.package)
    {
        for (size_t mi = 0; mi < materials.size() && mi < src.materials.size(); ++mi)
        {
            const auto& state = materials[mi];
            if (!state.layers.empty())
            {
                try
                {
                    const auto flat = FlattenLayers(mi);
                    images.push_back({src.materials[mi].name, BUPng::EncodeRGBA8(flat.rgba.data(), flat.width, flat.height), mi});
                    continue;
                }
                catch (const std::exception&)
                {
                }
            }
            // Prefer a loaded retexture file (already PNG/DDS on disk).
            if (state.useRetexture && !state.retexturePath.empty())
            {
                try
                {
                    const auto bytes = ReadFile(std::filesystem::u8path(state.retexturePath));
                    const auto image = DecodeTextureImage(bytes);
                    GlbTextureImage img;
                    img.name = src.materials[mi].name;
                    img.materialIndex = mi;
                    img.pngBytes = BUPng::EncodeRGBA8(image.rgba.data(), image.width, image.height);
                    images.push_back(std::move(img));
                    continue;
                }
                catch (...)
                {
                }
            }
            if (!state.packageTexture)
                continue;
            if (auto image = LoadGlbTexture(*state.texturePackage, *state.packageTexture, src.materials[mi].name, mi))
                images.push_back(std::move(*image));
        }
    }

    const RZHierarchy* skel = nullptr;
    if (animationSkeleton)
        skel = &*animationSkeleton;
    else if (isHierarchy && boneCount > 0)
    {
        // Hierarchy-only view: skeleton was loaded into bone* arrays but the
        // full RZHierarchy lives in animationRigs when a rig was chosen.
        if (selectedRig >= 0 && size_t(selectedRig) < animationRigs.size())
            skel = &animationRigs[size_t(selectedRig)];
    }

    const RZGeometrySkin* skinPtr = animationSkin ? &*animationSkin : nullptr;
    const RZHAnim* clipPtr = (includeAnimation && animationClip) ? &*animationClip : nullptr;

    ::ExportGeometryGlb(path, src, images, skel, skinPtr, clipPtr, 30.0f);
}

const std::optional<CMChunkResourceHeader>& ModelPreview::PackageTexture(size_t material) const
{
    return materials.at(material).packageTexture;
}

void ModelPreview::FrameCamera(bool resetRotation)
{
    if (resetRotation)
        camera.ResetRotation();
    BUAABB bounds = geometry.Bounds();
    if (isHierarchy && !bonePositions.empty())
    {
        bounds.mMin = bounds.mMax = bonePositions[0];
        for (const auto& position : bonePositions)
        {
            bounds.mMin.Min(position);
            bounds.mMax.Max(position);
        }
    }
    camera.Frame(bounds, cameraViewport.x / std::max(1.0f, cameraViewport.y));
    cameraDragButton = -1;
    frameOnDraw = false;
    renderDirty = true;
}

void ModelPreview::HandleCameraInput(const ImVec2& origin, bool blocked)
{
    const ImGuiIO& io = ImGui::GetIO();
    const BUVector2 mouse(io.MousePos.x - origin.x, io.MousePos.y - origin.y);
    const bool hovered = ImGui::IsItemHovered() && !blocked;

    if (cameraDragButton >= 0 && (!ImGui::IsItemActive() || !ImGui::IsMouseDown(cameraDragButton)))
        cameraDragButton = -1;
    if (cameraDragButton < 0 && hovered && ImGui::IsItemActive())
    {
        for (int button : {ImGuiMouseButton_Left, ImGuiMouseButton_Middle, ImGuiMouseButton_Right})
        {
            if (!ImGui::IsMouseClicked(button))
                continue;
            cameraDragButton = button;
            cameraPanning = button != ImGuiMouseButton_Left || io.KeyShift;
            camera.BeginOrbit(mouse, cameraViewport);
            break;
        }
    }
    else if (cameraDragButton >= 0 && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0))
    {
        if (cameraPanning)
            camera.Pan(BUVector2(io.MouseDelta.x, io.MouseDelta.y), cameraViewport);
        else
            camera.Orbit(mouse, cameraViewport);
        renderDirty = true;
    }
    if (cameraDragButton >= 0)
        ImGui::SetMouseCursor(cameraPanning ? ImGuiMouseCursor_ResizeAll : ImGuiMouseCursor_Hand);

    if (!hovered)
        return;
    if (io.MouseWheel != 0)
    {
        camera.Zoom(io.MouseWheel, mouse, cameraViewport);
        renderDirty = true;
    }
    if (!io.WantTextInput && !io.KeyCtrl && !io.KeySuper && !io.KeyAlt)
    {
        if (ImGui::IsKeyPressed(ImGuiKey_Home, false))
            FrameCamera(true);
        else if (ImGui::IsKeyPressed(ImGuiKey_F, false))
            FrameCamera();
    }
}

void ModelPreview::RenderFrame(int width, int height)
{
    if (isHierarchy)
    {
        renderer.RenderSkeleton(bonePositions, boneParents, camera, width, height, selectedBone);
        return;
    }
    const bool skinShaded = animationSkin && skinShading != SkinShading::Material;
    if (vertexColorsDirty)
    {
        renderer.SetVertexColors(skinShaded ? SkinVertexColors(*animationSkin, skinShading, selectedBone)
                                            : std::vector<std::vector<float>>{});
        vertexColorsDirty = false;
    }
    auto styles = MeshStyles();
    if (skinShaded)
        for (auto& style : styles)
        {
            style.vertexColors = true;
            style.visible = true;
        }
    if (animationSkin) renderer.UpdateVertices(geometry.meshes);
    const ModelRenderer::BoneOverlay bones{&bonePositions, &boneParents, selectedBone};
    renderer.Render(geometry.meshes, styles, camera, twoSided, width, height,
                    showSkeleton && !bonePositions.empty() ? &bones : nullptr);
}

std::vector<ModelRenderer::MeshStyle> ModelPreview::MeshStyles()
{
    std::vector<ModelRenderer::MeshStyle> styles(geometry.meshes.size());
    for (size_t i = 0; i < styles.size(); ++i)
    {
        const RZGeometry::Mesh& mesh = geometry.meshes[i];
        const bool hasMaterial = mesh.material < geometry.materials.size();
        ModelRenderer::MeshStyle& style = styles[i];
        style.texture = textured && mesh.hasUV ? MaterialTexture(mesh.material) : 0;
        // Textured view follows the game: a mesh without a base texture (a reflection-only bracer) still draws in
        // its material colour; materials invisible until the game animates them do not.
        style.visible = !textured || showInvisibleMaterials || !hasMaterial ||
            !DrawsNothingAtRest(geometry.materials[mesh.material]);
        style.uvDivisor = mesh.integerUV ? uvDivisor : 1.0f;
        style.alphaCutout = hasMaterial && materials[mesh.material].alphaCutout;
        const float* color = textured && hasMaterial ? geometry.materials[mesh.material].color
            : kMeshPalette[mesh.material % std::size(kMeshPalette)];
        std::copy_n(color, 3, style.color);
    }
    return styles;
}

unsigned int ModelPreview::MaterialTexture(size_t index)
{
    if (index >= materials.size())
        return 0;
    MaterialState& material = materials[index];
    if (!material.layers.empty())
        if (const unsigned int layered = LayeredTexture(index))
            return layered;
    if (material.useRetexture && material.retexture.id)
        return material.retexture.id;
    if (material.textureRequested)
        return material.texture.id;
    material.textureRequested = true;
    if (!material.packageTexture || !material.texturePackage)
        return 0;

    const CMChunkMaterialInfo& info = geometry.materials[index];
    try
    {
        const RZTexture texture = RZTexture::Load(*material.texturePackage, *material.packageTexture);
        if (!texture.desc.Is2D() || texture.desc.width > ModelRenderer::kMaxTextureSize ||
            texture.desc.height > ModelRenderer::kMaxTextureSize)
            throw std::runtime_error("Unsupported or oversized material texture.");
        material.texture = renderer.UploadTexture(texture.DecodeLevel0(), texture.desc.width, texture.desc.height,
            info.clamp == 1);
    }
    catch (const std::exception& ex)
    {
        Log("Texture " + info.name + ": " + ex.what());
    }
    return material.texture.id;
}

void ModelPreview::Log(std::string message)
{
    logMessages.push_back(std::move(message));
}
