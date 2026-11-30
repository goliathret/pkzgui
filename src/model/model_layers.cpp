#include "model/model_preview.h"
#include "platform/platform.h"
#include "texture/texture.h"
#include "imgui.h"
#include <algorithm>
#include <cctype>
#include <iterator>
#include <stdexcept>

namespace
{
    constexpr float kPadding = 8.0f;
    constexpr const char* kAddLayerPopup = "Add layer";
    constexpr int kVisibleLayerRows = 5;

    const char* KindName(TextureLayer::Kind kind)
    {
        return kind == TextureLayer::Kind::Image ? "Image" : kind == TextureLayer::Kind::Color ? "Color" : "Adjust";
    }
}

BUPng::Image ModelPreview::LayerBase(size_t index) const
{
    const MaterialState& material = materials.at(index);
    if (material.useRetexture && !material.retexturePath.empty())
        return DecodeTextureImage(ReadFile(std::filesystem::u8path(material.retexturePath)));
    if (!material.packageTexture || !shown.package)
        throw std::runtime_error("This material has no texture to layer on.");
    const RZTexture texture = RZTexture::Load(*shown.package, *material.packageTexture);
    if (!texture.desc.Is2D())
        throw std::runtime_error("Only 2D textures can be layered.");
    return {texture.PreviewWidth(), texture.desc.height, texture.DecodeLevel0()};
}

void ModelPreview::InvalidateLayerBase(size_t index)
{
    materials.at(index).layerBase = {};
    LayersChanged(index);
}

void ModelPreview::LayersChanged(size_t index)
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
    LayersChanged(index);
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
    LayersChanged(index);
}

void ModelPreview::MoveLayer(size_t index, size_t layer, int direction)
{
    auto& layers = materials.at(index).layers;
    const int target = int(layer) + direction;
    if (layer >= layers.size() || target < 0 || target >= int(layers.size()))
        return;
    std::swap(layers[layer], layers[size_t(target)]);
    selectedLayer = target;
    LayersChanged(index);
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
    if (SelectionKey::Of(session) != shown || index >= materials.size() || !materials[index].packageTexture)
        throw std::runtime_error("Select a material with a texture in this package first.");
    const CMChunkResourceHeader header = *materials[index].packageTexture;
    const RZTexture texture = RZTexture::Load(*shown.package, header);
    ReplaceTexture(session, header, FlattenLayers(index), texture.PreviewWidth(), texture.desc.height);
    materials[index].layers.clear();
    LayersChanged(index);
    Log("Layers flattened into " + header.GetName() + ". Save the package to write to disk.");
}

bool ModelPreview::DrawLayersPanel(const ImVec2& origin, const ImVec2& area, PackageSession* session, GLFWwindow* window)
{
    if (isHierarchy || materials.empty() || area.x < 64 || area.y < 48)
        return false;
    const float fontSize = ImGui::GetFontSize();
    const float frame = ImGui::GetFrameHeight();
    const ImVec2 position(origin.x + kPadding, origin.y + kPadding);
    const float width = std::min(area.x - kPadding * 2, fontSize * (layersOpen ? 16.0f : 6.5f));
    float maxHeight = area.y - kPadding * 2;
    if (position.x + width + kPadding > hudLeft)
        maxHeight = std::min(maxHeight, hudTop - position.y - kPadding);
    const bool open = layersOpen && maxHeight >= frame * 4;
    if (maxHeight < frame + kPadding * 2)
        return false;

    ImVec4 background = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    background.w = 0.95f;
    ImGui::SetCursorScreenPos(position);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, background);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(kPadding, kPadding));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 3));
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0), ImVec2(width, maxHeight));
    ImGui::BeginChild("Model layers", ImVec2(width, 0),
        ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeY);

    if (ImGui::ArrowButton("##Toggle layers", open ? ImGuiDir_Down : ImGuiDir_Right))
        layersOpen = !layersOpen;
    ImGui::SameLine();
    ImGui::TextUnformatted("Layers");
    if (open)
    {
        const size_t index = size_t(selectedMaterial);
        const MaterialState& material = materials[index];
        DrawMaterialCombo("##Layer material");
        if (!material.packageTexture && !material.retexture.id)
            ImGui::TextDisabled("No texture to layer on.");
        else
        {
            try
            {
                DrawLayerList(index);
                DrawLayerProperties(index);
                DrawLayerActions(index, session, window);
            }
            catch (const std::exception& ex)
            {
                Log("Layers: " + std::string(ex.what()));
            }
        }
    }
    else
        ImGui::SetItemTooltip("Stack images, colors and adjustments on a material's texture.");

    const ImVec2 size = ImGui::GetWindowSize();
    const bool active = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && ImGui::IsAnyItemActive();
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    return active || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) ||
        ImGui::IsMouseHoveringRect(position, ImVec2(position.x + size.x, position.y + size.y));
}

void ModelPreview::DrawLayerList(size_t index)
{
    auto& layers = materials[index].layers;
    selectedLayer = std::clamp(selectedLayer, -1, int(layers.size()) - 1);
    const int rows = std::min(int(layers.size()) + 1, kVisibleLayerRows);
    ImGui::BeginChild("##Layer list", ImVec2(-1, ImGui::GetFrameHeightWithSpacing() * rows + kPadding),
        ImGuiChildFlags_Borders);
    for (int i = int(layers.size()) - 1; i >= 0; --i)
    {
        TextureLayer& layer = layers[size_t(i)];
        ImGui::PushID(i);
        if (ImGui::Checkbox("##Visible", &layer.visible))
            LayersChanged(index);
        ImGui::SetItemTooltip(layer.visible ? "Hide layer" : "Show layer");
        ImGui::SameLine();
        const std::string label = layer.name + "##Layer";
        if (ImGui::Selectable(label.c_str(), selectedLayer == i, 0, ImVec2(0, ImGui::GetFrameHeight())))
            selectedLayer = i;
        ImGui::SetItemTooltip("%s layer, %s, %.0f%%", KindName(layer.kind), kLayerBlendNames[int(layer.blend)],
            layer.opacity * 100);
        ImGui::PopID();
    }
    bool base = true;
    ImGui::BeginDisabled();
    ImGui::Checkbox("##Base", &base);
    ImGui::EndDisabled();
    ImGui::SameLine();
    const MaterialState& material = materials[index];
    const std::string baseName = material.useRetexture && !material.retexturePath.empty()
        ? FileName(material.retexturePath)
        : material.packageTexture ? material.packageTexture->GetName() : std::string("Base");
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", baseName.c_str());
    ImGui::SetItemTooltip("Base texture: %s", baseName.c_str());
    ImGui::EndChild();
}

void ModelPreview::DrawLayerProperties(size_t index)
{
    auto& layers = materials[index].layers;
    if (selectedLayer < 0 || selectedLayer >= int(layers.size()))
        return;
    TextureLayer& layer = layers[size_t(selectedLayer)];
    ImGui::PushItemWidth(-ImGui::GetFontSize() * 4.5f);
    bool changed = false;
    int blend = int(layer.blend);
    if (ImGui::Combo("Blend", &blend, kLayerBlendNames, int(std::size(kLayerBlendNames))))
    {
        layer.blend = LayerBlend(blend);
        changed = true;
    }
    changed |= ImGui::SliderFloat("Opacity", &layer.opacity, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    switch (layer.kind)
    {
    case TextureLayer::Kind::Image:
        changed |= ImGui::DragFloat("Scale", &layer.scale, 0.005f, 0.05f, 8, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        changed |= ImGui::DragFloat2("Offset", layer.offset, 0.002f, -1, 1, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetItemTooltip("Scale 1 and offset 0 stretch the image over the whole texture.");
        break;
    case TextureLayer::Kind::Color:
        changed |= ImGui::ColorEdit3("Color", layer.color);
        break;
    case TextureLayer::Kind::Adjust:
        changed |= ImGui::SliderFloat("Hue", &layer.hue, -180, 180, "%.0f deg", ImGuiSliderFlags_AlwaysClamp);
        changed |= ImGui::SliderFloat("Saturation", &layer.saturation, -1, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        changed |= ImGui::SliderFloat("Brightness", &layer.brightness, -1, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        break;
    }
    ImGui::PopItemWidth();
    if (changed)
        LayersChanged(index);
}

void ModelPreview::DrawLayerActions(size_t index, PackageSession* session, GLFWwindow* window)
{
    const auto& layers = materials[index].layers;
    const bool hasSelection = selectedLayer >= 0 && selectedLayer < int(layers.size());
    if (ImGui::Button("Add"))
        ImGui::OpenPopup(kAddLayerPopup);
    if (ImGui::BeginPopup(kAddLayerPopup))
    {
        if (ImGui::MenuItem("Image...", nullptr, false, window != nullptr))
        {
            const auto path = PickOpenFile(window, "Image", "png,bmp,dds");
            if (!path.empty())
                AddImageLayer(index, path);
        }
        if (ImGui::MenuItem("Color fill"))
        {
            TextureLayer layer;
            layer.kind = TextureLayer::Kind::Color;
            layer.name = "Color fill";
            layer.blend = LayerBlend::Multiply;
            AddLayer(index, std::move(layer));
        }
        if (ImGui::MenuItem("Hue / Saturation"))
        {
            TextureLayer layer;
            layer.kind = TextureLayer::Kind::Adjust;
            layer.name = "Hue / Saturation";
            AddLayer(index, std::move(layer));
        }
        ImGui::EndPopup();
    }
    ImGui::BeginDisabled(!hasSelection);
    ImGui::SameLine();
    if (ImGui::ArrowButton("##Layer up", ImGuiDir_Up))
        MoveLayer(index, size_t(selectedLayer), 1);
    ImGui::SetItemTooltip("Move layer up");
    ImGui::SameLine();
    if (ImGui::ArrowButton("##Layer down", ImGuiDir_Down))
        MoveLayer(index, size_t(selectedLayer), -1);
    ImGui::SetItemTooltip("Move layer down");
    ImGui::SameLine();
    if (ImGui::Button("Delete", ImVec2(-1, 0)))
        RemoveLayer(index, size_t(selectedLayer));
    ImGui::EndDisabled();

    ImGui::BeginDisabled(layers.empty());
    const float half = std::max(1.0f, (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2);
    ImGui::BeginDisabled(!session || !materials[index].packageTexture);
    const bool apply = ImGui::Button("Apply", ImVec2(half, 0));
    ImGui::SetItemTooltip("Flatten the layers into the package texture. Save writes the package.");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!window);
    const bool exportImage = ImGui::Button("Export...", ImVec2(-1, 0));
    ImGui::SetItemTooltip("Save the flattened texture as PNG or BMP.");
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (apply)
        ApplyLayers(*session, index);
    if (exportImage)
    {
        const auto path = PickSaveFile(window, "PNG or BMP image", "png,bmp",
            SanitizeFileName(geometry.materials[index].name) + "_layers.png");
        if (!path.empty())
        {
            ExportLayers(index, path);
            Log("Flattened layers exported: " + path);
        }
    }
}
