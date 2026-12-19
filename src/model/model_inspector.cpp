// The model's part of the inspector: rows for the Fields tab, the material / texture layer stack for the Layers
// tab, and the Properties panel for what the stack has selected.
#include "model/model_preview.h"
#include "model/environment_export.h"
#include "platform/platform.h"
#include "texture/texture.h"
#include "ui/widgets.h"
#include "imgui.h"
#include <algorithm>
#include <cctype>
#include <iterator>
#include <stdexcept>

namespace
{
    constexpr const char* kAddLayerPopup = "Add layer";

    const char* KindName(TextureLayer::Kind kind)
    {
        return kind == TextureLayer::Kind::Image ? "Image" : kind == TextureLayer::Kind::Color ? "Color" : "Adjust";
    }

    // SetItemTooltip skips disabled items; these explain why a control is off.
    void Tooltip(const char* text)
    {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("%s", text);
    }

    float HalfWidth()
    {
        return std::max(1.0f, (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2);
    }

    void Info(const char* text)
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", text);
    }

    std::string Lowercase(std::string text)
    {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return text;
    }

    // The texture a sampler slot names, from the exporter's source path (Y:\...\X_N[Hi].dds -> X_N[Hi]).
    std::string SamplerName(const CMChunkMaterialInfo::Sampler& sampler)
    {
        if (!sampler.crc)
            return "Lightmap (bound per instance)";
        std::string name = sampler.sourcePath.substr(sampler.sourcePath.find_last_of("\\/") + 1);
        const size_t dot = name.find_last_of('.');
        if (dot != std::string::npos)
            name.erase(dot);
        return name.empty() ? HexString(sampler.crc) : name;
    }

    // Beenox suffixes name each slot's job.
    const char* SamplerRole(const std::string& name)
    {
        const std::string lower = Lowercase(name.substr(0, name.find('[')));
        const auto endsWith = [&](const char* suffix) {
            const size_t length = std::char_traits<char>::length(suffix);
            return lower.size() >= length && lower.compare(lower.size() - length, length, suffix) == 0;
        };
        if (lower.find("rimlight") != std::string::npos || endsWith("_rl"))
            return "rim light";
        if (endsWith("_cm"))
            return "reflection";
        if (endsWith("_n"))
            return "normal";
        if (endsWith("_s"))
            return "specular";
        if (endsWith("_lm") || lower.rfind("lightmap", 0) == 0)
            return "lightmap";
        if (endsWith("_mk") || endsWith("_mask"))
            return "mask";
        if (endsWith("_d") || endsWith("_da"))
            return "colour";
        return "texture";
    }
}

void ModelPreview::DrawFields() const
{
    if (!active || !error.empty())
        return;
    if (isHierarchy)
    {
        if (animationHierarchyCRC && animationClip && animationSkeleton)
        {
            FieldRow("Animation", animationClip->name);
            FieldRow("Hierarchy", animationSkeleton->name);
            FieldRow("Duration", std::to_string(animationClip->info.duration) + " s");
            FieldRow("Tracks", std::to_string(animationClip->tracks.size()));
        }
        else
            FieldRow("Hierarchy", name);
        FieldRow("bones", std::to_string(boneCount));
        return;
    }
    if (environment)
    {
        FieldRow("Environment part", name);
        FieldRow("parts", std::to_string(environment->parts.size()));
        FieldRow("placed instances", std::to_string(environment->instanceCount));
        FieldRow("preview space",
            environment->parts[environmentPart].localSpace ? "Object local space" : "Baked world geometry");
    }
    FieldRow("meshes", std::to_string(geometry.meshes.size()));
    FieldRow("materials", std::to_string(geometry.materials.size()));
    FieldRow("vertices", std::to_string(vertexCount));
    FieldRow("triangles", std::to_string(triangleCount));
    if (skinSummary)
    {
        FieldRow("skin", std::to_string(skinSummary->weighted) + " of " + std::to_string(skinSummary->vertices) +
                " vertices weighted, up to " + std::to_string(skinSummary->maxInfluences) + " bones each");
        FieldRow("rig", animationSkeleton ? animationSkeleton->name : "none selected");
        FieldRow("glTF export", GlbExportSummary());
    }
}

bool ModelPreview::MaterialListed(size_t material) const
{
    // Environment parts reference a shared material list; only the ones this part draws matter.
    return !environment || MaterialMeshCount(material);
}

std::string ModelPreview::TextureSourceName(uint32_t crc) const
{
    if (crc && crc != UINT32_MAX)
        for (const auto& material : geometry.materials)
            for (const auto& sampler : material.samplers)
                if (sampler.crc == crc && !sampler.sourcePath.empty())
                    return SamplerName(sampler);
    return {};
}

std::string ModelPreview::TextureLabel(size_t index) const
{
    const MaterialState& material = materials[index];
    if (material.useRetexture && !material.retexturePath.empty())
        return FileName(material.retexturePath);
    if (material.packageTexture)
        return material.packageTexture->GetName();
    const CMChunkMaterialInfo& info = geometry.materials[index];
    if (info.textureCRC && info.textureCRC != UINT32_MAX)
    {
        const auto name = TextureSourceName(info.textureCRC);
        return "Missing " + (name.empty() ? HexString(info.textureCRC) : name);
    }
    return info.samplers.empty() ? "No textures" : "No base texture";
}

void ModelPreview::SelectLayer(size_t material, int layer)
{
    selectedMaterial = int(material);
    selectedLayer = layer;
}

void ModelPreview::DrawLayers(PackageSession& session, GLFWwindow* window)
{
    editSession = &session;
    if (!error.empty() || isHierarchy || materials.empty())
    {
        ImGui::TextDisabled("%s", isHierarchy ? "A hierarchy has no materials or textures."
                                              : "This model has no materials.");
        return;
    }
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
        ImGuiTableFlags_BordersOuterH | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX;
    const float toolbar = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y + 4;
    const float height = std::max(ImGui::GetFrameHeight() * 4, ImGui::GetContentRegionAvail().y - toolbar);
    if (ImGui::BeginTable("Layer stack", 3, flags, ImVec2(0, height)))
    {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Show", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_IndentDisable);
        ImGui::TableSetupColumn("Layer", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_IndentEnable);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_IndentDisable);
        ImGui::TableHeadersRow();
        try
        {
            for (size_t i = 0; i < materials.size(); ++i)
                if (MaterialListed(i))
                    DrawMaterialStack(session, i);
        }
        catch (const std::exception& ex)
        {
            Log("Layers: " + std::string(ex.what()));
        }
        ImGui::EndTable();
    }
    DrawLayerToolbar(window);
}

void ModelPreview::DrawMaterialStack(PackageSession& session, size_t index)
{
    MaterialState& material = materials[index];
    const size_t meshes = MaterialMeshCount(index);
    const bool materialSelected = selectedMaterial == int(index) && selectedLayer < 0;
    ImGui::PushID(int(index));

    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(1);
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_AllowOverlap |
        ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_FramePadding;
    if (materialSelected)
        flags |= ImGuiTreeNodeFlags_Selected;
    if (!material.layers.empty())
        flags |= ImGuiTreeNodeFlags_DefaultOpen;
    if (!meshes)
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    const bool open = ImGui::TreeNodeEx("##Material", flags, "%s", geometry.materials[index].name.c_str());
    if (!meshes)
        ImGui::PopStyleColor();
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
        SelectLayer(index, -1);
    ImGui::SetItemTooltip("%s\n%s", geometry.materials[index].name.c_str(),
        meshes ? "Click for its texture tools and flags; expand for its texture layers."
               : "No mesh draws this material: the game swaps it in at run time (ghost, evade or damage states).");

    ImGui::TableSetColumnIndex(2);
    const std::string info = !meshes ? "swap-in"
        : MaterialHidden(index)       ? "hidden"
        : meshes == 1                 ? "1 mesh"
                                      : std::to_string(meshes) + " meshes";
    Info(info.c_str());
    ImGui::TableSetColumnIndex(0);
    if (meshes)
        DrawVisibilityToggle(session, index);

    if (open)
    {
        auto& layers = material.layers;
        for (int layer = int(layers.size()) - 1; layer >= 0; --layer)
        {
            TextureLayer& entry = layers[size_t(layer)];
            ImGui::PushID(layer);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(1);
            ImGuiTreeNodeFlags leaf = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen |
                ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_FramePadding;
            if (selectedMaterial == int(index) && selectedLayer == layer)
                leaf |= ImGuiTreeNodeFlags_Selected;
            ImGui::TreeNodeEx("##Layer", leaf, "%s", entry.name.c_str());
            if (ImGui::IsItemClicked())
                SelectLayer(index, layer);
            ImGui::SetItemTooltip("%s layer", KindName(entry.kind));
            ImGui::TableSetColumnIndex(2);
            Info((std::string(kLayerBlendNames[int(entry.blend)]) + " " +
                     std::to_string(int(entry.opacity * 100 + 0.5f)) + "%").c_str());
            ImGui::TableSetColumnIndex(0);
            if (ImGui::Checkbox("##Visible", &entry.visible))
                LayersChanged(index);
            Tooltip(entry.visible ? "Hide this layer in the preview" : "Show this layer in the preview");
            ImGui::PopID();
        }

        // The material's texture slots, base colour first in stage order; layers above stack onto the base.
        const CMChunkMaterialInfo& info = geometry.materials[index];
        bool baseShown = false;
        const auto textureRow = [&](const std::string& label, const char* role, const std::string& tooltip,
                                    const ResourceLocation* target) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(1);
            if (target)
            {
                if (ImGui::TextLink(label.c_str()))
                    textureLink = *target;
                ImGui::SetItemTooltip("%s\nOpen the package texture", tooltip.c_str());
            }
            else
            {
                ImGui::TextDisabled("%s", label.c_str());
                ImGui::SetItemTooltip("%s", tooltip.c_str());
            }
            ImGui::TableSetColumnIndex(2);
            Info(role);
        };
        for (size_t slot = 0; slot < info.samplers.size(); ++slot)
        {
            const auto& sampler = info.samplers[slot];
            const bool base = !baseShown && info.textureCRC && sampler.crc == info.textureCRC;
            baseShown |= base;
            const auto* target = TextureLocation(sampler.crc);
            const std::string label = target ? CMChunkResourceHeader(*target->header).GetName()
                                             : SamplerName(sampler);
            ImGui::PushID(int(slot));
            textureRow(label,
                base ? (material.useRetexture && !material.retexturePath.empty() ? "retexture" : "base")
                     : SamplerRole(label),
                "Slot " + std::to_string(slot) + ": " + (sampler.sourcePath.empty() ? label : sampler.sourcePath) +
                    (base ? "\nBase colour: layers and retextures apply to this texture." : ""),
                target);
            ImGui::PopID();
        }
        if (info.samplers.empty())
            textureRow("No textures", "", "This material samples no texture.", nullptr);
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void ModelPreview::DrawVisibilityToggle(PackageSession& session, size_t index)
{
    const bool hidden = MaterialHidden(index);
    const bool locked = !shownGeometry || (hidden && !CanShowMaterial(index));
    bool shown = !hidden;
    ImGui::BeginDisabled(locked);
    const bool changed = ImGui::Checkbox("##In game", &shown);
    ImGui::EndDisabled();
    Tooltip(!shownGeometry ? "Environment materials cannot be hidden here."
        : locked ? "Hidden in the package. Its original triangles are not stored there; open an unedited copy to get "
                   "them back."
        : hidden ? "Hidden in game. Check to restore its meshes (while this package is open)."
                 : "Shown in game. Uncheck to hide every mesh drawn with this material: their triangles collapse to "
                   "zero area, while the meshes, the material and every count stay, so the game loads the model as "
                   "before. Deleting them instead crashes the game's loader.");
    if (changed)
        SetMaterialHidden(session, index, !shown);
}

void ModelPreview::DrawLayerToolbar(GLFWwindow* window)
{
    const size_t index = size_t(selectedMaterial);
    if (index >= materials.size())
        return;
    const MaterialState& material = materials[index];
    const bool canLayer = material.packageTexture || material.retexture.id;
    const bool layerSelected = selectedLayer >= 0 && selectedLayer < int(material.layers.size());
    try
    {
        ImGui::BeginDisabled(!canLayer);
        if (ImGui::Button("Add layer"))
            ImGui::OpenPopup(kAddLayerPopup);
        ImGui::EndDisabled();
        Tooltip(canLayer ? "Stack an image, colour or adjustment on the selected material's texture."
                         : "The selected material has no texture in this package to layer on.");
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
        ImGui::BeginDisabled(!layerSelected);
        ImGui::SameLine();
        if (ImGui::ArrowButton("##Layer up", ImGuiDir_Up))
            MoveLayer(index, size_t(selectedLayer), 1);
        Tooltip("Move layer up");
        ImGui::SameLine();
        if (ImGui::ArrowButton("##Layer down", ImGuiDir_Down))
            MoveLayer(index, size_t(selectedLayer), -1);
        Tooltip("Move layer down");
        ImGui::SameLine();
        if (ImGui::Button("Delete"))
            RemoveLayer(index, size_t(selectedLayer));
        ImGui::EndDisabled();
    }
    catch (const std::exception& ex)
    {
        Log("Layers: " + std::string(ex.what()));
    }
}

void ModelPreview::DrawProperties(PackageSession& session, GLFWwindow* window)
{
    editSession = &session;
    if (!error.empty())
    {
        ImGui::TextDisabled("Preview unavailable. See Debug log.");
        return;
    }
    if (isHierarchy)
    {
        ImGui::TextDisabled("A hierarchy has no materials or meshes to edit.");
        return;
    }
    try
    {
        const size_t index = size_t(selectedMaterial);
        if (index < materials.size())
        {
            if (selectedLayer >= 0 && selectedLayer < int(materials[index].layers.size()))
                DrawLayerProperties(session, window, index);
            else
                DrawMaterialProperties(session, window, index);
        }
        if (InspectorSection("Model export"))
            DrawGeometryIO(session, window);
    }
    catch (const std::exception& ex)
    {
        Log("Model: " + std::string(ex.what()));
    }
}

void ModelPreview::DrawMaterialProperties(PackageSession& session, GLFWwindow* window, size_t index)
{
    const CMChunkMaterialInfo& info = geometry.materials[index];
    const size_t meshes = MaterialMeshCount(index);
    ImGui::SeparatorText(info.name.c_str());
    if (meshes)
    {
        if (shownGeometry)
        {
            DrawVisibilityToggle(session, index);
            ImGui::SameLine();
            ImGui::TextUnformatted("Shown in game");
        }
        ImGui::SameLine();
        ImGui::TextDisabled(meshes == 1 ? "(1 mesh)" : "(%zu meshes)", meshes);
    }
    else
        ImGui::TextWrapped("No mesh draws this material. The game swaps it in at run time.");

    if (shownGeometry && materials.size() > 1 && ImGui::BeginCombo("Swap material with", "Choose material..."))
    {
        for (size_t other = 0; other < materials.size(); ++other)
        {
            if (other == index)
                continue;
            const std::string label = std::to_string(other) + "  " + geometry.materials[other].name;
            if (ImGui::Selectable(label.c_str()))
            {
                try { SwapMaterials(session, index, other); }
                catch (const std::exception& ex) { session.error = ex.what(); }
            }
        }
        ImGui::EndCombo();
    }

    DrawTextureTools(session, window, index);
    if (!materials[index].layers.empty())
        DrawFlattenActions(session, window, index);
    DrawMaterialFlags(session, index);

    ImGui::BeginDisabled(info.passes.empty());
    const bool exportShaders = ImGui::Button("Export material shaders...", ImVec2(-1, 0));
    ImGui::EndDisabled();
    Tooltip("Shader containers and binding metadata for XenosRecomp.");
    if (exportShaders)
    {
        const auto path = PickSaveFile(window, "Shader containers", "bin", SanitizeFileName(info.name) + ".bin");
        if (!path.empty())
        {
            ExportMaterialShaders(info, path);
            Log("Shader containers and binding metadata exported for XenosRecomp: " + path);
        }
    }
}

void ModelPreview::DrawTextureTools(PackageSession& session, GLFWwindow* window, size_t index)
{
    const MaterialState& material = materials[index];
    ImGui::SeparatorText("Texture");
    if (const auto* target = TextureLocation(geometry.materials[index].textureCRC))
    {
        if (ImGui::TextLink(material.packageTexture->GetName().c_str()))
            textureLink = *target;
        Tooltip("Open this texture in the package tree.");
    }
    else
        ImGui::TextWrapped("%s", TextureLabel(index).c_str());

    if (ImGui::RadioButton("Package", !material.useRetexture))
        UsePackageTexture(index);
    ImGui::SameLine();
    ImGui::BeginDisabled(!material.retexture.id);
    const bool useRetexture = ImGui::RadioButton("Retexture", material.useRetexture);
    ImGui::EndDisabled();
    Tooltip("Preview a PNG, BMP or DDS on this material without changing the package.");
    if (useRetexture)
        UseRetexture(index);

    ImGui::BeginDisabled(!material.packageTexture);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Extract");
    const float buttonWidth = std::max(1.0f,
        (ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Extract").x - ImGui::GetStyle().ItemSpacing.x * 3) / 3);
    for (ImageFormat format : {ImageFormat::Png, ImageFormat::Bmp, ImageFormat::Dds})
    {
        const std::string extension = ImageFormatExtension(format);
        std::string label = extension;
        std::transform(label.begin(), label.end(), label.begin(), [](unsigned char c) { return char(std::toupper(c)); });
        ImGui::SameLine();
        if (!ImGui::Button(label.c_str(), ImVec2(buttonWidth, 0)))
            continue;
        const auto& header = *material.packageTexture;
        const auto path = PickSaveFile(window, ImageFormatFilter(format), extension.c_str(),
            SanitizeFileName(header.GetName()) + "." + extension);
        if (!path.empty())
        {
            ExtractTexture(*material.texturePackage, header, path);
            Log("Package texture extracted: " + path);
        }
    }
    ImGui::EndDisabled();

    if (ImGui::Button("Load retexture...", ImVec2(-1, 0)))
    {
        const auto path = PickOpenFile(window, "Image", "png,bmp,dds");
        if (!path.empty())
            LoadRetexture(index, path);
    }
    if (material.retexturePath.empty())
        return;
    const float half = HalfWidth();
    const bool reload = ImGui::Button("Reload", ImVec2(half, 0));
    ImGui::SameLine();
    const bool clear = ImGui::Button("Clear", ImVec2(-1, 0));
    if (reload)
        LoadRetexture(index, std::string(material.retexturePath));
    else if (clear)
    {
        ClearRetexture(index);
        return;
    }
    ImGui::BeginDisabled(!material.packageTexture || material.texturePackage != session.package.get());
    const bool apply = ImGui::Button("Apply retexture to package", ImVec2(-1, 0));
    ImGui::EndDisabled();
    Tooltip("Replaces every use of this texture in the package. Save writes it to disk.");
    if (apply)
        ApplyRetexture(session, index);
}

void ModelPreview::DrawFlattenActions(PackageSession& session, GLFWwindow* window, size_t index)
{
    const float half = HalfWidth();
    ImGui::BeginDisabled(!materials[index].packageTexture || materials[index].texturePackage != session.package.get());
    const bool apply = ImGui::Button("Apply layers", ImVec2(half, 0));
    ImGui::EndDisabled();
    Tooltip("Flatten the layers into the package texture. Save writes the package.");
    ImGui::SameLine();
    ImGui::BeginDisabled(!window);
    const bool exportImage = ImGui::Button("Export flattened...", ImVec2(-1, 0));
    ImGui::EndDisabled();
    Tooltip("Save the flattened texture as PNG or BMP.");
    if (apply)
        ApplyLayers(session, index);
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

void ModelPreview::DrawMaterialFlags(PackageSession& session, size_t index)
{
    const auto* source = geometry.materials[index].source;
    if (source && (source->isLittleEndian || source->version != CMChunkMaterialInfo::kVersionEOT))
        return;
    constexpr uint32_t kCellShading = 0x00080000u;
    constexpr uint32_t kRimLighting = 0x08000000u;
    uint32_t flags = geometry.materials[index].flags;
    bool cellShading = (flags & kCellShading) != 0;
    bool rimLighting = (flags & kRimLighting) != 0;

    ImGui::SeparatorText("Flags");
    bool changed = ImGui::Checkbox("Cell shading", &cellShading);
    ImGui::SetItemTooltip("MaterialFlags::CELLSHADING (0x00080000). Saved into the package on change.");
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Rim lighting", &rimLighting);
    ImGui::SetItemTooltip("MaterialFlags::RIM_LIGHTING (0x08000000). Saved into the package on change.");
    if (!changed)
        return;
    flags = cellShading ? flags | kCellShading : flags & ~kCellShading;
    flags = rimLighting ? flags | kRimLighting : flags & ~kRimLighting;
    ApplyMaterialFlags(session, index, flags);
}

void ModelPreview::DrawLayerProperties(PackageSession& session, GLFWwindow* window, size_t index)
{
    TextureLayer& layer = materials[index].layers[size_t(selectedLayer)];
    ImGui::SeparatorText(layer.name.c_str());
    ImGui::TextDisabled("%s layer on %s", KindName(layer.kind), geometry.materials[index].name.c_str());

    ImGui::PushItemWidth(-ImGui::GetFontSize() * 5.5f);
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
    ImGui::Spacing();
    DrawFlattenActions(session, window, index);
}

void ModelPreview::DrawGeometryIO(PackageSession& session, GLFWwindow* window)
{
    const bool canExport = !geometry.meshes.empty();
    const float half = HalfWidth();
    ImGui::BeginDisabled(!canExport);
    const bool exportObj = ImGui::Button("OBJ...", ImVec2(half, 0));
    Tooltip("Wavefront OBJ: decoded positions, normals, UVs and triangles; one object per mesh.");
    ImGui::SameLine();
    const bool exportGlb = ImGui::Button("glTF (.glb)...", ImVec2(-1, 0));
    Tooltip(GlbExportSummary().c_str());
    ImGui::EndDisabled();
    if (environment)
    {
        const bool exportArea = ImGui::Button("Export entire environment (.glb)...", ImVec2(-1, 0));
        Tooltip("Export baked geometry and placed render-octree props using their original transforms.");
        if (exportArea)
        {
            try
            {
                const auto path = PickSaveFile(window, "glTF binary", "glb",
                    SanitizeFileName(environment->name) + "_environment.glb");
                if (!path.empty())
                {
                    const auto header = session.SelectedResource();
                    if (!header || !session.package)
                        throw std::runtime_error("Select an environment first.");
                    const auto instances = ExportEnvironmentGlb(path, *session.package, *header, *environment);
                    Log("Exported entire environment with " + std::to_string(instances) + " placed props to " + path);
                }
            }
            catch (const std::exception& ex)
            {
                session.error = ex.what();
            }
        }
    }
    if (animationSkin)
    {
        const std::string rigLabel =
            rigPackage ? "Rigs also from " + RigPackageName() + "..." : std::string("Rig from another package...");
        if (ImGui::Button(rigLabel.c_str(), ImVec2(-1, 0)))
        {
            const auto path = PickOpenFile(window, "Goliath package", "pak,pkz");
            if (!path.empty())
            {
                LoadRigPackage(path);
                Log("Rig package: " + RigPackageName() + " is searched for rigs and clips.");
            }
        }
        Tooltip("Costumes and DLC suits use a rig kept in another package. Pick the package that holds it (for "
                "example BaseGameplay.pak) to get bones, weights and clips.");
    }
    if (exportObj)
    {
        const auto path = PickSaveFile(window, "Wavefront OBJ", "obj", SanitizeFileName(name) + ".obj");
        if (!path.empty())
        {
            ExportGeometryObj(path);
            Log("Exported OBJ: " + path);
        }
    }
    if (exportGlb)
    {
        const auto path = PickSaveFile(window, "glTF binary", "glb", SanitizeFileName(name) + ".glb");
        if (!path.empty())
        {
            const bool withAnimation = animationClip.has_value();
            ExportGeometryGlb(path, withAnimation);
            std::string detail = "Exported glTF: " + path;
            if (animationSkeleton)
                detail += " (skeleton " + std::to_string(animationSkeleton->bones.size()) + " bones)";
            if (withAnimation)
                detail += " + animation \"" + animationClip->name + "\"";
            Log(detail);
        }
    }
}
