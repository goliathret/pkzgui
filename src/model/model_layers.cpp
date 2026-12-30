#include "model/model_preview.h"
#include "platform/platform.h"
#include "texture/texture.h"
#include <algorithm>
#include <cctype>
#include <stdexcept>

BUPng::Image ModelPreview::LayerBase(size_t index) const
{
    const MaterialState& material = materials.at(index);
    if (material.useRetexture && !material.retexturePath.empty())
        return DecodeTextureImage(ReadFile(std::filesystem::u8path(material.retexturePath)));
    if (!material.packageTexture || !material.texturePackage)
        throw std::runtime_error("This material has no texture to layer on.");
    const RZTexture texture = RZTexture::Load(*material.texturePackage, *material.packageTexture);
    if (!texture.desc.Is2D())
        throw std::runtime_error("Only 2D textures can be layered.");
    return {texture.PreviewWidth(), texture.desc.height, texture.DecodeLevel0()};
}

void ModelPreview::InvalidateLayerBase(size_t index)
{
    materials.at(index).layerBase = {};
    InvalidateLayers(index);
}

void ModelPreview::InvalidateLayers(size_t index)
{
    MaterialState& material = materials.at(index);
    material.compositeDirty = true;
    if (material.layers.empty())
        renderer.DeleteTexture(material.composite);
    renderDirty = true;
}

unsigned int ModelPreview::LayeredTexture(size_t index)
{
    MaterialState& material = materials[index];
    if (!material.compositeDirty)
        return material.composite.id;
    material.compositeDirty = false;
    try
    {
        if (material.layerBase.rgba.empty())
            material.layerBase = LayerBase(index);
        const auto rgba = CompositeLayers(material.layerBase, material.layers);
        renderer.DeleteTexture(material.composite);
        material.composite = renderer.UploadTexture(rgba, material.layerBase.width, material.layerBase.height,
            geometry.materials[index].clamp == 1);
    }
    catch (const std::exception& ex)
    {
        renderer.DeleteTexture(material.composite);
        Log("Layers for " + geometry.materials[index].name + ": " + ex.what());
    }
    return material.composite.id;
}

void ModelPreview::AddLayer(size_t index, TextureLayer layer)
{
    if (index >= materials.size())
        throw std::runtime_error("Select a material first.");
    auto& layers = materials[index].layers;
    layers.push_back(std::move(layer));
    selectedLayer = int(layers.size()) - 1;
    InvalidateLayers(index);
    textured = true;
}

void ModelPreview::AddImageLayer(size_t index, const std::string& path)
{
    TextureLayer layer;
    layer.name = FileName(path);
    layer.image = DecodeTextureImage(ReadFile(std::filesystem::u8path(path)));
    if (layer.image.width > kMaxTextureSize || layer.image.height > kMaxTextureSize)
        throw std::runtime_error("Layer images must be at most 4096 pixels per side.");
    AddLayer(index, std::move(layer));
}

void ModelPreview::RemoveLayer(size_t index, size_t layer)
{
    auto& layers = materials.at(index).layers;
    if (layer >= layers.size())
        return;
    layers.erase(layers.begin() + std::ptrdiff_t(layer));
    selectedLayer = std::min(selectedLayer, int(layers.size()) - 1);
    InvalidateLayers(index);
}

void ModelPreview::MoveLayer(size_t index, size_t layer, int direction)
{
    auto& layers = materials.at(index).layers;
    const int target = int(layer) + direction;
    if (layer >= layers.size() || target < 0 || target >= int(layers.size()))
        return;
    std::swap(layers[layer], layers[size_t(target)]);
    selectedLayer = target;
    InvalidateLayers(index);
}

BUPng::Image ModelPreview::FlattenLayers(size_t index) const
{
    BUPng::Image image = LayerBase(index);
    image.rgba = CompositeLayers(image, materials.at(index).layers);
    return image;
}

void ModelPreview::ExportLayers(size_t index, const std::string& path) const
{
    const BUPng::Image image = FlattenLayers(index);
    auto extension = std::filesystem::u8path(path).extension().u8string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return std::tolower(c); });
    WriteFile(std::filesystem::u8path(path),
        EncodeImage(extension == ".bmp" ? ImageFormat::Bmp : ImageFormat::Png, image.rgba.data(), image.width, image.height));
}

void ModelPreview::ApplyLayers(PackageSession& session, size_t index)
{
    if (SelectionKey::Of(session) != shown || index >= materials.size() ||
        !materials[index].packageTexture || materials[index].texturePackage != shown.package)
        throw std::runtime_error("Select a material with a texture in this package first.");
    const CMChunkResourceHeader header = *materials[index].packageTexture;
    const auto image = FlattenLayers(index);
    ReplaceTexture(session, header, image, image.width, image.height);
    materials[index].layers.clear();
    InvalidateLayers(index);
    Log("Layers flattened into " + header.GetName() + ". Save the package to write to disk.");
}
