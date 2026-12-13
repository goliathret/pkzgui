#pragma once
#include "Resource/RZGeometry.h"
#include "Resource/RZHierarchy.h"
#include "Resource/RZHAnim.h"
#include "Resource/RZGeometrySkin.h"
#include "Resource/RZTexture.h"
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct GlbTextureImage
{
    std::string name;
    std::vector<uint8_t> pngBytes;
    size_t materialIndex = 0;
    bool emissive = false;
};

std::optional<GlbTextureImage> LoadGlbTexture(const PKPackage& package, const CMChunkResourceHeader& texture,
    const std::string& name, size_t materialIndex);

void ExportGeometryGlb(const std::string& path,
    const RZGeometry& geometry,
    const std::vector<GlbTextureImage>& textures,
    const RZHierarchy* skeleton = nullptr,
    const RZGeometrySkin* skin = nullptr,
    const RZHAnim* clip = nullptr,
    float sampleHz = 30.0f);


struct GlbMeshRange
{
    std::string name;
    size_t firstPrimitive;
    size_t primitiveCount;
};

struct GlbSceneNode
{
    std::string name;
    size_t mesh;
    std::optional<BUMatrix> transform;
};

void ExportStaticSceneGlb(const std::string& path, const RZGeometry& geometry,
    const std::vector<GlbTextureImage>& textures, const std::vector<GlbMeshRange>& meshes,
    const std::vector<GlbSceneNode>& nodes);
