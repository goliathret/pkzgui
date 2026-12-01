#include "model/model_preview.h"
#include "platform/platform.h"
#include "imgui.h"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <stdexcept>

namespace
{
    constexpr float kOverlayPadding = 8.0f;
    constexpr const char* kViewControlsPopup = "Model view controls";
    constexpr const char* kAdjustmentsPopup = "Model adjustments";

    std::string JsonString(const std::string& text)
    {
        static const char* hex = "0123456789abcdef";
        std::string result = "\"";
        for (unsigned char c : text)
        {
            if (c == '"' || c == '\\')
            {
                result += '\\';
                result += char(c);
            }
            else if (c < 32)
            {
                result += "\\u00";
                result += hex[c >> 4];
                result += hex[c & 15];
            }
            else
                result += char(c);
        }
        return result + '"';
    }

    const char* Separator(size_t index)
    {
        return index ? "," : "";
    }

    void WriteSamplers(std::ostringstream& json, const CMChunkMaterialInfo& material)
    {
        json << ",\n  \"samplers\": [";
        for (size_t i = 0; i < material.samplers.size(); ++i)
        {
            const auto& sampler = material.samplers[i];
            json << Separator(i) << "\n    {\"slot\":" << i << ",\"crc\":" << sampler.crc
                << ",\"clamp\":" << unsigned(sampler.clamp)
                << ",\"sourcePath\":" << JsonString(sampler.sourcePath) << '}';
        }
        json << "\n  ]";
    }

    void WriteShader(std::ostringstream& json, std::vector<uint8_t>& binary, const char* stage,
        const CMChunkMaterialInfo& material, const CMChunkMaterialInfo::ShaderRecord& record)
    {
        const auto container = material.ShaderContainer(record);
        json << ",\"" << stage << "\":{\"offset\":" << binary.size() << ",\"size\":" << container.size() << '}';
        binary.insert(binary.end(), container.begin(), container.end());
    }

    void WritePasses(std::ostringstream& json, const CMChunkMaterialInfo& material, std::vector<uint8_t>& binary)
    {
        json << ",\n  \"passes\": [";
        for (size_t i = 0; i < material.passes.size(); ++i)
        {
            const auto& pass = material.passes[i];
            json << Separator(i) << "\n    {\"technique\":" << pass.technique << ",\"variant\":" << pass.variant
                << ",\"format\":" << pass.format;
            WriteShader(json, binary, "vertex", material, pass.vertex);
            WriteShader(json, binary, "pixel", material, pass.pixel);
            json << '}';
        }
        json << "\n  ]";
    }

    void WriteDeclarations(std::ostringstream& json, const CMChunkMaterialInfo& material)
    {
        json << ",\n  \"declarations\": [";
        for (size_t i = 0; i < material.declarations.size(); ++i)
        {
            const auto& declaration = material.declarations[i];
            json << Separator(i) << "\n    {\"format\":" << declaration.format << ",\"technique\":" << declaration.technique
                << ",\"variant\":" << declaration.variant << ",\"attributes\":[";
            for (size_t j = 0; j < declaration.elements.size(); ++j)
            {
                const auto& element = declaration.elements[j];
                json << Separator(j) << "{\"stream\":" << element.stream << ",\"offset\":" << element.offset
                    << ",\"type\":" << element.type << ",\"usage\":" << unsigned(element.usage)
                    << ",\"index\":" << unsigned(element.index) << '}';
            }
            json << "]}";
        }
        json << "\n  ]";
    }
}

bool ModelPreview::DrawOverlay(const ImVec2& origin, const ImVec2& area)
{
    if (area.x < 64 || area.y < 48)
        return false;

    const float fontSize = ImGui::GetFontSize();
    const bool compact = area.x < fontSize * 16 || area.y < ImGui::GetFrameHeightWithSpacing() * 4;
    const bool collapsed = overlayCollapsed && !compact;
    const int rows =
        compact || collapsed ? 1
                             : (3 + (!animationRigs.empty() || animationSkin.has_value()) + !materials.empty() +
                                bool(environment));
    const ImVec2 size(std::min(area.x - kOverlayPadding * 2, fontSize * (collapsed ? 10 : 18)),
        std::min(area.y - kOverlayPadding * 2, (ImGui::GetFrameHeight() + 3) * rows + kOverlayPadding * 2));
    const ImVec2 position(origin.x + area.x - size.x - kOverlayPadding, origin.y + area.y - size.y - kOverlayPadding);

    ImVec4 background = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    background.w = 0.95f;
    ImGui::SetCursorScreenPos(position);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, background);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(kOverlayPadding, kOverlayPadding));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 3));
    ImGui::BeginChild("Model HUD", size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);

    if (compact)
    {
        if (ImGui::Button("View...", ImVec2(-1, 0)))
            ImGui::OpenPopup(kViewControlsPopup);
        ImGui::SetNextWindowSizeConstraints(ImVec2(fontSize * 18, 0), ImGui::GetMainViewport()->WorkSize);
        if (ImGui::BeginPopup(kViewControlsPopup))
        {
            DrawOverlayControls(false, true);
            ImGui::EndPopup();
        }
    }
    else
        DrawOverlayControls(collapsed, false);

    const bool capturesInput =
        ImGui::IsMouseHoveringRect(position, ImVec2(position.x + size.x, position.y + size.y)) ||
        ImGui::IsPopupOpen(kAdjustmentsPopup) || ImGui::IsPopupOpen(kViewControlsPopup) ||
        ImGui::IsPopupOpen("Animation playback") || ImGui::IsPopupOpen(kSkinPopup);
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    return capturesInput;
}

void ModelPreview::DrawOverlayControls(bool collapsed, bool insidePopup)
{
    if (ImGui::ArrowButton("##Collapse model HUD", collapsed ? ImGuiDir_Right : ImGuiDir_Down))
    {
        overlayCollapsed = !overlayCollapsed;
        if (insidePopup)
            ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemTooltip(collapsed ? "Expand model controls" : "Condense model controls");
    ImGui::SameLine();
    if (!collapsed)
    {
        ImGui::TextUnformatted("Model controls");
        ImGui::SetItemTooltip("Left drag: free rotation\nRight / middle drag or Shift+left: pan\nScroll: "
                              "zoom toward cursor\nF: frame model / Home: reset view");
    }
    if (ImGui::Checkbox("Textures", &textured))
        renderDirty = true;
    if (collapsed)
        return;

    if (ImGui::Checkbox("Two-sided", &twoSided))
        renderDirty = true;
    ImGui::SameLine();
    if (ImGui::Button("Frame model"))
        FrameCamera();
    ImGui::SetItemTooltip("Frame the current model or skeleton (F). Home resets the view rotation too.");
    if (environment)
    {
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##Environment part", environment->parts[environmentPart].name.c_str(),
                              ImGuiComboFlags_HeightLarge))
        {
            ImGui::InputTextWithHint("##Part filter", "Find a section or prop...", environmentFilter,
                                     sizeof(environmentFilter));
            const std::string filter(environmentFilter);
            for (size_t part = 0; part < environment->parts.size(); ++part)
            {
                const auto& entry = environment->parts[part];
                if (entry.primitives.empty())
                    continue;
                const auto match = std::search(
                    entry.name.begin(), entry.name.end(), filter.begin(), filter.end(),
                    [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
                if (!filter.empty() && match == entry.name.end())
                    continue;
                if (ImGui::Selectable(environment->parts[part].name.c_str(), part == environmentPart))
                {
                    try
                    {
                        SelectEnvironmentPart(part);
                    }
                    catch (const std::exception& error)
                    {
                        Log(error.what());
                    }
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Baked world sections or individual objects in local space.");
    }
    DrawAnimationControls();
    DrawSkinControls();
    if (materials.empty())
        return;

    if (ImGui::Button("Adjustments..."))
        ImGui::OpenPopup(kAdjustmentsPopup);
    if (!ImGui::BeginPopup(kAdjustmentsPopup))
        return;
    if (ImGui::Button("Reset view"))
        FrameCamera(true);
    DrawMaterialCombo("##Adjustment material");
    if (ImGui::Checkbox("Cutout alpha", &materials[selectedMaterial].alphaCutout))
        renderDirty = true;
    ImGui::SetItemTooltip("Use the selected material's texture alpha as a cutout mask.");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
    if (ImGui::DragFloat("UV divisor", &uvDivisor, 1, 1, 65536, "%.0f", ImGuiSliderFlags_AlwaysClamp))
        renderDirty = true;
    ImGui::SetItemTooltip("Integer UV coordinates only. OfficeSuit uses 1024; animated UV transforms are not emulated.");
    if (ImGui::Checkbox("Show invisible materials", &showInvisibleMaterials))
        renderDirty = true;
    ImGui::SetItemTooltip("Also draw, in textured view, materials the game keeps invisible until it animates them "
                          "(SpiderMan2099's folded wings and effect shell, holograms that are off).");
    ImGui::EndPopup();
}

void ModelPreview::DrawMaterialCombo(const char* id)
{
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo(id, geometry.materials[selectedMaterial].name.c_str()))
    {
        for (size_t i = 0; i < geometry.materials.size(); ++i)
        {
            const bool used = std::any_of(geometry.meshes.begin(), geometry.meshes.end(),
                                          [&](const auto& mesh) { return mesh.material == i; });
            if (environment && !used)
                continue;
            if (ImGui::Selectable(geometry.materials[i].name.c_str(), selectedMaterial == int(i)))
                SelectLayer(i, -1);
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Material");
}

void ExportMaterialShaders(const CMChunkMaterialInfo& material, const std::string& path)
{
    std::vector<uint8_t> binary;
    std::ostringstream json;
    json << "{\n  \"version\": 1,\n  \"material\": " << JsonString(material.name)
        << ",\n  \"materialFlags\": " << material.flags;
    WriteSamplers(json, material);
    WritePasses(json, material, binary);
    WriteDeclarations(json, material);
    json << "\n}\n";

    if (binary.empty())
        throw std::runtime_error("This material has no embedded shader containers.");
    WriteFile(std::filesystem::u8path(path), binary);
    const std::string manifest = json.str();
    WriteFile(std::filesystem::u8path(path + ".json"), std::vector<uint8_t>(manifest.begin(), manifest.end()));
}
