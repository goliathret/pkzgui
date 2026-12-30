#include "ui/workspace.h"
#include "ui/widgets.h"
#include "platform/platform.h"
#include <algorithm>
#include <cfloat>
#include <iterator>
#include <utility>

namespace
{
    constexpr float kGap = 4.0f;
    const ImVec2 kPanelPadding(8, 8);
    const ImVec2 kInspectorPadding(10, 8);
    constexpr const char* kReplaceTexturePopup = "Replace texture";
    constexpr const char* kModelPicturePopup = "Put picture on model";
    constexpr const char* kExtractAllPopup = "Extract all";
    constexpr const char* kErrorPopup = "Operation failed";

    Command TextureFormatButton(const char* label, Command png, Command bmp, Command dds)
    {
        ImGui::PushID(label);
        if (ImGui::Button(label))
            ImGui::OpenPopup("Format");
        Command choice = Command::None;
        if (ImGui::BeginPopup("Format"))
        {
            if (ImGui::MenuItem("PNG...")) choice = png;
            if (ImGui::MenuItem("BMP...")) choice = bmp;
            if (ImGui::MenuItem("DDS...")) choice = dds;
            ImGui::EndPopup();
        }
        ImGui::PopID();
        return choice;
    }

    void DrawChunkFields(const CMChunk& chunk)
    {
        FieldRow("Chunk", ToString(chunk.GetIDToEnum()));
        FieldRow("ID", HexString(chunk.GetMaskedID()));
        FieldRow("Version", std::to_string(chunk.version));
        FieldRow("Length", std::to_string(chunk.length));
        FieldRow("Offset", HexString(chunk.offset));
        FieldRow("Header Size", std::to_string(chunk.HeaderSize()));
        FieldRow("Children", std::to_string(chunk.children.size()));
    }

    void DrawChunkBytes(const CMChunk& chunk)
    {
        constexpr size_t bytesPerRow = 16;
        constexpr char hex[] = "0123456789ABCDEF";
        const auto& bytes = chunk.data;
        ImGuiListClipper rows;
        rows.Begin(int((bytes.size() + bytesPerRow - 1) / bytesPerRow));
        while (rows.Step())
            for (int row = rows.DisplayStart; row < rows.DisplayEnd; ++row)
            {
                const size_t offset = size_t(row) * bytesPerRow;
                const std::string address = HexString(offset);
                std::string line = address + "  ";
                std::string text;
                for (size_t i = 0; i < bytesPerRow && offset + i < bytes.size(); ++i)
                {
                    const auto byte = bytes[offset + i];
                    line += hex[byte >> 4];
                    line += hex[byte & 15];
                    line += ' ';
                    text += byte >= 32 && byte < 127 ? char(byte) : '.';
                }
                line.resize(address.size() + 2 + bytesPerRow * 3, ' ');
                line += "  " + text;
                ImGui::TextUnformatted(line.c_str());
            }
    }

    void DrawResourceFields(const CMChunkResourceHeader& header)
    {
        FieldRow("name", header.GetName());
        FieldRow("type", PackageResourceTypeName(header));
        FieldRow("type ID", HexString(header.GetRawResourceType()));
        FieldRow("crc", HexString(header.GetCRC()));
        FieldRow("languageMask", HexString(header.GetLanguageMask()));
        FieldRow("qualityLevel", std::to_string(header.GetQualityLevel()));
        FieldRow("dataOffset", HexString(header.GetDataOffset()));
        FieldRow("postLoadDataCRC", HexString(header.GetPostLoadDataCRC()));
    }

    void DrawPackageIcon(ImVec2 center, float size, bool dirty)
    {
        auto* draw = ImGui::GetWindowDrawList();
        const auto color = ImGui::GetColorU32(ImGuiCol_Text);
        const float x = center.x, y = center.y;
        const float radius = size * .32f;
        const ImVec2 outline[] = {
            {x, y - radius}, {x + radius, y - radius * .48f}, {x + radius, y + radius * .48f},
            {x, y + radius}, {x - radius, y + radius * .48f}, {x - radius, y - radius * .48f},
        };
        draw->AddPolyline(outline, int(std::size(outline)), color, ImDrawFlags_Closed, 1.f);
        draw->AddLine(outline[1], center, color);
        draw->AddLine(outline[3], center, color);
        draw->AddLine(outline[5], center, color);
        if (dirty)
            draw->AddCircleFilled({x + radius, y - radius}, 2.f, ImGui::GetColorU32(ImGuiCol_CheckMark));
    }

    void DialogLabel(const char* text)
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(text);
        ImGui::SameLine(ImGui::GetFontSize() * 8);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 24);
    }

    template<typename Entries>
    void NamedCombo(const char* id, const char* hint, const Entries& entries, int& selected)
    {
        if (!ImGui::BeginCombo(id, selected < 0 ? hint : entries[size_t(selected)].second.c_str()))
            return;
        for (int i = 0; i < int(entries.size()); ++i)
        {
            ImGui::PushID(i);
            if (ImGui::Selectable(entries[size_t(i)].second.c_str(), selected == i))
                selected = i;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
}

Workspace::Workspace(GLFWwindow* window) : window(window), loggedStatus(session.status)
{
}

void Workspace::Open(const std::string& path)
{
    BeginPackageLoad(path, true);
}

void Workspace::PrepareFrame()
{
    PollBackgroundWork();
    if (requestedPackage && IsReady())
    {
        FocusPackage(*requestedPackage);
        requestedPackage.reset();
    }
    if (const auto texture = modelPreview.TakeTextureLink(session); texture && !IsBusy())
        OpenAssetLink(*texture.package, *texture.chunk);
    NavigateAssetLink();
    NavigateTextureReference();
}

void Workspace::Draw(bool* back)
{
    PrepareFrame();
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("Workspace", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    if (back)
    {
        ImGui::BeginDisabled(IsBusy());
        if (ImGui::Button("Back to games"))
            *back = true;
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!IsReady());
        if (ImGui::Button("Open package..."))
            Execute(Command::OpenPackage);
        ImGui::EndDisabled();
    }

    const float statusHeight = ImGui::GetFrameHeight();
    const float bodyHeight = std::max(1.0f, ImGui::GetContentRegionAvail().y - statusHeight);
    const float width = ImGui::GetContentRegionAvail().x;
    panes.inspectorWidth = std::clamp(panes.inspectorWidth, 180.0f, std::max(180.0f, width * 0.45f));

    DrawMainColumn(std::max(1.0f, width - panes.inspectorWidth - kGap), bodyHeight);
    ImGui::SameLine(0, 0);
    Splitter("Fields splitter", ImVec2(kGap, bodyHeight), SplitAxis::Horizontal, panes.inspectorWidth, -1.0f);
    ImGui::SameLine(0, 0);
    DrawInspectorColumn(bodyHeight);
    DrawStatusBar(statusHeight);

    ImGui::End();
    ImGui::PopStyleVar();

    DrawDialogs();
}

void Workspace::DrawEmbedded()
{
    PrepareFrame();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("EmbeddedWorkspace", ImVec2(0, 0), ImGuiChildFlags_None);

    const float statusHeight = ImGui::GetFrameHeight();
    const float bodyHeight = std::max(1.0f, ImGui::GetContentRegionAvail().y - statusHeight);
    const float width = ImGui::GetContentRegionAvail().x;
    panes.inspectorWidth = std::clamp(panes.inspectorWidth, 180.0f, std::max(180.0f, width * 0.45f));

    DrawMainColumn(std::max(1.0f, width - panes.inspectorWidth - kGap), bodyHeight);
    ImGui::SameLine(0, 0);
    Splitter("Fields splitter", ImVec2(kGap, bodyHeight), SplitAxis::Horizontal, panes.inspectorWidth, -1.0f);
    ImGui::SameLine(0, 0);
    DrawInspectorColumn(bodyHeight);
    DrawStatusBar(statusHeight);

    ImGui::EndChild();
    ImGui::PopStyleVar();

    DrawDialogs();
}

void Workspace::DrawDialogs()
{
    DrawBusyOverlay();
    DrawReplaceTextureDialog();
    DrawModelPictureDialog();
    DrawExtractAllDialog();
    DrawDependencyDialog();
    DrawErrorDialog();
}

void Workspace::DrawMainColumn(float width, float height)
{
    panes.chunksWidth = std::clamp(panes.chunksWidth, 100.0f, std::max(100.0f, width - 120.0f));
    panes.logHeight = std::clamp(panes.logHeight, 60.0f, std::max(60.0f, height - 160.0f));

    ImGui::BeginChild("Main panels", ImVec2(width, height));
    ImGui::BeginChild("Upper panels", ImVec2(0, height - panes.logHeight - kGap));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, kPanelPadding);
    ImGui::BeginDisabled(IsBusy());
    DrawChunkPanel();
    ImGui::SameLine(0, 0);
    Splitter("Chunk splitter", ImVec2(kGap, ImGui::GetContentRegionAvail().y), SplitAxis::Horizontal, panes.chunksWidth);
    ImGui::SameLine(0, 0);
    RefreshSelection();
    DrawResourcePanel();
    ImGui::EndDisabled();
    ImGui::PopStyleVar();
    ImGui::EndChild();

    Splitter("Log splitter", ImVec2(width, kGap), SplitAxis::Vertical, panes.logHeight, -1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, kPanelPadding);
    DrawLogPanel();
    ImGui::PopStyleVar();
    ImGui::EndChild();
}

void Workspace::DrawChunkPanel()
{
    BeginPanel("Chunks", ImVec2(panes.chunksWidth, 0), ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoNavInputs);
    PanelTitle("Chunks");
    const SelectionKey key{session.package.get(), nullptr, session.revision};
    const bool rebuilt = key != searchKey;
    if (rebuilt)
    {
        packageSearch.Build(session.package.get(), session.Mod());
        searchKey = key;
    }
    if (focusSearch)
    {
        ImGui::SetKeyboardFocusHere();
        focusSearch = false;
    }
    const float sortWidth = ImGui::GetFontSize() * 7 + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x * 2;
    const bool sameLine = ImGui::GetContentRegionAvail().x >= sortWidth + ImGui::GetFontSize() * 8;
    ImGui::SetNextItemWidth(sameLine ? -sortWidth : -1);
    const bool changed = ImGui::InputTextWithHint("##Package search", "Search names, types, IDs...", searchText,
        sizeof(searchText), ImGuiInputTextFlags_EscapeClearsAll);
    if (sameLine)
        ImGui::SameLine();
    DrawSortControls();
    const bool resorted = sorter.Update(session);
    if (changed || rebuilt)
        packageSearch.Filter(searchText);
    if (changed || rebuilt || resorted)
        packageSearch.Sort(sorter);
    if (changed && !searchText[0])
        tree.reveal = true;
    if (searchText[0])
        DrawSearchResults();
    else if (session.package)
        DrawChunkTree(session, sorter, tree);
    HandleChunkKeys();
    ImGui::EndChild();
}

void Workspace::DrawSortControls()
{
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
    if (ImGui::BeginCombo("##Sort", kSortKeyNames[int(sorter.key)]))
    {
        for (int i = 0; i < int(std::size(kSortKeyNames)); ++i)
            if (ImGui::Selectable(kSortKeyNames[i], int(sorter.key) == i))
                sorter.key = SortKey(i);
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Sort by");
    ImGui::SameLine();
    if (ImGui::ArrowButton("##Sort direction", sorter.descending ? ImGuiDir_Down : ImGuiDir_Up))
        sorter.descending = !sorter.descending;
    ImGui::SetItemTooltip(sorter.descending ? "Descending" : "Ascending");
}

void Workspace::DrawSearchResults()
{
    ImGui::TextDisabled("%zu matches", packageSearch.Count());
    ImGuiListClipper clipper;
    clipper.Begin(int(packageSearch.Count()));
    if (followResult >= 0 && followResult < int(packageSearch.Count()))
        clipper.IncludeItemByIndex(followResult);
    while (clipper.Step())
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
        {
            const auto& result = packageSearch.Result(size_t(row));
            ImGui::PushID(result.chunk);
            if (ImGui::Selectable(result.label.c_str(), result.chunk == session.selected))
                session.selected = result.chunk;
            if (row == followResult)
                KeepItemVisible();
            ImGui::SetItemTooltip("%s", result.path.c_str());
            ImGui::PopID();
        }
    followResult = -1;
}

void Workspace::HandleChunkKeys()
{
    const ImGuiIO& io = ImGui::GetIO();
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) || io.KeyCtrl || io.KeySuper || io.KeyAlt)
        return;
    const int page = std::max(1, int(ImGui::GetWindowHeight() / ImGui::GetFrameHeightWithSpacing()) - 1);
    int step = ImGui::IsKeyPressed(ImGuiKey_DownArrow) ? 1
        : ImGui::IsKeyPressed(ImGuiKey_UpArrow)        ? -1
        : ImGui::IsKeyPressed(ImGuiKey_PageDown)       ? page
        : ImGui::IsKeyPressed(ImGuiKey_PageUp)         ? -page
                                                       : 0;
    const bool browsing = !searchText[0] && !io.WantTextInput;
    const bool expand = browsing && ImGui::IsKeyPressed(ImGuiKey_RightArrow);
    const bool collapse = browsing && ImGui::IsKeyPressed(ImGuiKey_LeftArrow);
    if (!step && !expand && !collapse)
        return;

    std::vector<ChunkRow> results;
    if (searchText[0])
        for (size_t i = 0; i < packageSearch.Count(); ++i)
            results.push_back({packageSearch.Result(i).chunk});
    const auto& rows = searchText[0] ? results : tree.rows;
    if (rows.empty())
        return;
    const auto current = std::find_if(rows.begin(), rows.end(),
        [&](const ChunkRow& row) { return row.chunk == session.selected; });
    if (current == rows.end())
        step = 0;
    else if (expand && !current->chunk->children.empty())
    {
        if (!current->open)
        {
            tree.toggle = current->chunk;
            tree.toggleOpen = true;
        }
        step = current->open;
    }
    else if (collapse)
    {
        if (current->open)
        {
            tree.toggle = current->chunk;
            tree.toggleOpen = false;
        }
        else if (current->parent)
            step = int(std::find_if(rows.begin(), rows.end(),
                           [&](const ChunkRow& row) { return row.chunk == current->parent; }) - current);
    }
    const int index = current == rows.end() ? 0 : int(current - rows.begin());
    const int target = std::clamp(index + step, 0, int(rows.size()) - 1);
    session.selected = rows[size_t(target)].chunk;
    tree.follow = true;
    followResult = searchText[0] ? target : -1;
}

void Workspace::DrawResourcePanel()
{
    BeginPanel("Resource view", ImVec2(0, 0));
    PanelTitle("Resource view");
    if (session.selected && session.selected->GetMaskedID() == Gen_PackagesInfo)
        DrawPackageCatalog(*session.selected);
    else if (texturePreview.IsActive())
        texturePreview.Draw();
    else if (modelPreview.IsActive())
    {
        if (modelPreview.HasMissingBaseTextures() && ImGui::SmallButton("Load texture package..."))
        {
            modelPreview.SetTextured(true);
            OpenDependencyDialog(false);
        }
        modelPreview.Draw();
    }
    else if (hudPreview.IsActive())
        hudPreview.Draw();
    else if (stringEditor.IsActive())
        stringEditor.Draw(session);
    else if (scenePreview.IsActive())
    {
        if (scenePreview.UsesDependencies() && ImGui::SmallButton("Add dependency package..."))
            OpenPackage(false);
        Execute(scenePreview.Draw(player, audio));
    }
    else if (shownGraph)
        DrawParamGraph();
    else if (showAnimCue)
        DrawAnimCue();
    else if (audio)
        Execute(DrawAudioPreview(*audio, player));
    else if (modPreview.IsActive())
        Execute(modPreview.Draw());
    else if (session.selected)
    {
        const auto& chunk = *session.selected;
        if (resource)
            SelectableText("##Resource name", resource->GetName());
        if (!chunk.data.empty())
            DrawChunkBytes(chunk);
        else if (chunk.GetHasChildren())
            ImGui::TextDisabled("Select a child chunk to inspect its contents.");
        if (!assetReferences.empty())
            ImGui::TextDisabled("Follow this asset’s references in the Fields panel.");
    }
    else
        ImGui::TextDisabled("Select a resource to preview it.");
    ImGui::EndChild();
}

void Workspace::DrawLogPanel()
{
    for (std::string& message : modelPreview.TakeLogMessages())
        log.Add(std::move(message));
    BeginPanel("Debug log", ImVec2(0, 0));
    log.Draw();
    ImGui::EndChild();
}

void Workspace::DrawInspectorColumn(float height)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, kInspectorPadding);
    ImGui::BeginChild("Inspector column", ImVec2(0, height));
    const float top = ImGui::GetCursorPosY();
    const bool model = modelPreview.IsActive();
    const bool texture = resource && resource->GetResourceType() == kCMResourceType_Texture;
    const bool lower = model || texture;
    panes.lowerInspectorHeight = std::clamp(panes.lowerInspectorHeight, 100.0f, std::max(100.0f, height - 140.0f));
    const float upperHeight = lower ? std::max(1.0f, height - panes.lowerInspectorHeight - kGap) : height;

    BeginPanel("Inspector", ImVec2(0, upperHeight), ImGuiWindowFlags_NoScrollbar);
    ImGui::BeginDisabled(IsBusy());
    DrawInspectorTitle();
    if (model && ImGui::BeginTabBar("Inspector tabs"))
    {
        if (ImGui::BeginTabItem("Fields"))
        {
            ImGui::BeginChild("Fields tab");
            DrawFields();
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Layers"))
        {
            ImGui::Spacing();
            modelPreview.DrawLayers(session, window);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    else if (!model)
    {
        ImGui::BeginChild("Fields tab");
        DrawFields();
        ImGui::EndChild();
    }
    ImGui::EndDisabled();
    ImGui::EndChild();

    if (lower)
    {
        ImGui::SetCursorPosY(top + upperHeight);
        Splitter("Inspector splitter", ImVec2(ImGui::GetContentRegionAvail().x, kGap), SplitAxis::Vertical,
            panes.lowerInspectorHeight, -1.0f);
        ImGui::SetCursorPosY(top + upperHeight + kGap);
        if (model)
            DrawPropertiesPanel();
        else
            DrawTextureReferencesPanel();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void Workspace::DrawInspectorTitle()
{
    if (!session.selected)
    {
        PanelTitle("Inspector");
        return;
    }
    const std::string title = resource ? resource->GetName() : ToString(session.selected->GetIDToEnum());
    if (resource && resource->GetResourceType() == kCMResourceType_Texture)
    {
        if (ImGui::BeginTable("Texture header", 2))
        {
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            SelectableText("##Resource title", title);
            ImGui::SetItemTooltip("%s", title.c_str());
            ImGui::TextDisabled("Texture");
            ImGui::TableNextColumn();
            ImGui::BeginDisabled(!IsReady() || !texturePreview.IsActive());
            Execute(TextureFormatButton("Import", Command::ReplaceTexturePng, Command::ReplaceTextureBmp, Command::ReplaceTextureDds));
            ImGui::SameLine();
            Execute(TextureFormatButton("Export", Command::ExtractTexturePng, Command::ExtractTextureBmp, Command::ExtractTextureDds));
            ImGui::EndDisabled();
            ImGui::EndTable();
        }
        ImGui::Separator();
        return;
    }
    SelectableText("##Resource title", title);
    ImGui::SetItemTooltip("%s", title.c_str());
    if (resource)
    {
        std::string type = PackageResourceTypeName(*resource);
        if (type.rfind("kCMResourceType_", 0) == 0)
            type.erase(0, 16);
        ImGui::SameLine();
        ImGui::TextDisabled("%s", type.c_str());
    }
    ImGui::Separator();
}

void Workspace::DrawFields()
{
    if (!session.selected)
    {
        ImGui::TextDisabled("Open a package and select a chunk.");
        return;
    }
    const auto section = [](const char* label, bool open, auto&& rows) {
        if (InspectorSection(label, open) && BeginFieldTable(label))
        {
            rows();
            EndFieldTable();
        }
    };
    if (texturePreview.IsActive())
        section("Texture", true, [&] { texturePreview.DrawFields(); });
    if (modelPreview.IsActive())
        section(modelPreview.Error().empty() ? "Model" : "Model (failed to load)", true,
            [&] { modelPreview.DrawFields(); });
    if (hudPreview.IsActive())
        section("HUD", true, [&] { hudPreview.DrawFields(); });
    if (modPreview.IsActive())
        section("Mod file", true, [&] { modPreview.DrawFields(); });
    if (scenePreview.IsActive())
        section("Preview", true, [&] { scenePreview.DrawFields(); });
    if (audio || !audioError.empty())
        section("Audio", true, [&] {
            if (audio)
                DrawAudioFields(*audio);
            if (!audioError.empty())
                FieldRow("error", audioError);
        });
    if (resource)
        section("Resource header", true, [&] { DrawResourceFields(*resource); });
    DrawAssetReferences();
    if (InspectorSection("Chunk", !resource))
    {
        const auto& chunk = *session.selected;
        ImGui::BeginDisabled(!IsReady());
        if (ImGui::SmallButton("Export chunk..."))
            ExportChunk(chunk);
        if (resource && chunk.GetMaskedID() == GenSub_Resource)
        {
            const auto* payload = session.package->FindRootAtOffset(resource->GetDataOffset());
            if (payload && payload->GetMaskedID() == Gen_PostLoadData)
            {
                ImGui::SameLine();
                if (ImGui::SmallButton("Go to payload"))
                    OpenAssetLink(*session.package, *payload);
            }
        }
        ImGui::EndDisabled();
        if (BeginFieldTable("Chunk fields"))
        {
            DrawChunkFields(chunk);
            EndFieldTable();
        }
    }
}

void Workspace::DrawPropertiesPanel()
{
    BeginPanel("Properties", ImVec2(0, panes.lowerInspectorHeight));
    PanelTitle("Properties");
    ImGui::BeginDisabled(IsBusy());
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 4));
    modelPreview.DrawProperties(session, window);
    ImGui::PopStyleVar();
    ImGui::EndDisabled();
    ImGui::EndChild();
}

void Workspace::DrawTextureReferencesPanel()
{
    BeginPanel("Texture references", ImVec2(0, panes.lowerInspectorHeight));
    PanelTitle("Referenced by");
    ImGui::BeginDisabled(IsBusy());
    const SelectionKey key{session.package.get(), nullptr, session.revision};
    if (key != usageIndexKey)
    {
        textureUsageIndex.Build(session.package.get());
        usageIndexKey = key;
        usageSelection = {};
        for (const auto& warning : textureUsageIndex.Warnings())
            log.Add(warning);
    }
    const SelectionKey selection = SelectionKey::Of(session);
    if (selection != usageSelection)
    {
        textureUsages =
            resource ? textureUsageIndex.Find(*resource) : std::vector<TextureUsageIndex::Usage>{};
        usageSelection = selection;
    }
    if (textureUsages.empty())
        ImGui::TextWrapped("No model material references found in this package. Other resources or packages "
                           "may still use this texture.");
    for (size_t i = 0; i < textureUsages.size(); ++i)
    {
        const auto& usage = textureUsages[i];
        ImGui::PushID(int(i));
        if (ImGui::Button("View model"))
            pendingTextureReference = usage;
        ImGui::SetItemTooltip("%s\n%s\n%s", usage.resourceName.c_str(), usage.partName.c_str(),
                              usage.materialName.c_str());
        ImGui::SameLine();
        ImGui::TextUnformatted(usage.materialName.c_str());
        ImGui::TextDisabled("%s",
                            usage.partName.empty() ? usage.resourceName.c_str() : usage.partName.c_str());
        std::string slots = usage.baseColor ? "Base color" : "Texture sampler";
        for (size_t slot : usage.samplers)
            slots += " / slot " + std::to_string(slot);
        ImGui::TextDisabled("%s", slots.c_str());
        ImGui::Separator();
        ImGui::PopID();
    }
    ImGui::EndDisabled();
    ImGui::EndChild();
}

void Workspace::NavigateTextureReference()
{
    if (!pendingTextureReference)
        return;
    const auto usage = std::exchange(pendingTextureReference, std::nullopt);
    if (IsBusy() || usageIndexKey != SelectionKey{session.package.get(), nullptr, session.revision})
        return;
    try
    {
        session.selected = usage->resource;
        searchText[0] = 0;
        tree.reveal = true;
        RefreshSelection();
        if (usage->environmentPart >= 0)
            modelPreview.SelectEnvironmentPart(size_t(usage->environmentPart));
        modelPreview.SelectMaterial(usage->material);
        session.status = "Viewing " + usage->materialName + " in " + usage->resourceName;
    }
    catch (const std::exception& error)
    {
        session.error = error.what();
    }
}

void Workspace::DrawStatusBar(float height)
{
    ImGui::BeginChild("Status", ImVec2(0, height), ImGuiChildFlags_Borders);
    if (!packages.empty())
    {
        const float iconSize = std::min(height - 2.f, ImGui::GetFontSize() + 4.f);
        const float spacing = 3.f;
        const float barWidth = std::min(ImGui::GetContentRegionAvail().x * .55f,
                                        float(packages.size()) * (iconSize + spacing));
        ImGui::BeginChild("Open packages", {barWidth, ImGui::GetContentRegionAvail().y}, 0,
                          ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollbar);
        ImGui::BeginDisabled(!IsReady());
        for (size_t i = 0; i < packages.size(); ++i)
        {
            if (i)
                ImGui::SameLine(0, spacing);
            ImGui::PushID(static_cast<int>(i));
            const bool focused = focusedPackage == i;
            if (focused)
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
            const auto pixel = ImGui::GetCursorScreenPos();
            if (ImGui::Button("##Focus package", {iconSize, iconSize}))
                requestedPackage = i;
            if (focused)
            {
                ImGui::PopStyleColor();
                if (revealFocusedPackage)
                    ImGui::SetScrollHereX(.5f);
            }
            const auto& entry = PackageAt(i);
            DrawPackageIcon({pixel.x + iconSize / 2, pixel.y + iconSize / 2}, iconSize, entry.dirty);
            if (ImGui::BeginItemTooltip())
            {
                ImGui::TextUnformatted(FileName(entry.path).c_str());
                ImGui::TextDisabled("%s", packages[i].title.c_str());
                if (entry.dirty)
                    ImGui::TextDisabled("Unsaved changes");
                ImGui::EndTooltip();
            }
            ImGui::PopID();
        }
        ImGui::EndDisabled();
        if (ImGui::IsWindowHovered() && ImGui::GetScrollMaxX() > 0)
            ImGui::SetScrollX(ImGui::GetScrollX() - ImGui::GetIO().MouseWheel * (iconSize + spacing) * 2);
        ImGui::EndChild();
        revealFocusedPackage = false;
        ImGui::SameLine();
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(incomingPackage.IsLoading() ? "Loading package..." : session.status.c_str());
    ImGui::EndChild();
}

void Workspace::DrawBusyOverlay()
{
    if (!IsBusy())
        return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::Begin("Loading", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
    if (bulkExport.IsRunning())
    {
        const size_t done = bulkExport.Done(), total = std::max<size_t>(1, bulkExport.Total());
        ImGui::Text("Extracting %zu of %zu", std::min(done + 1, total), total);
        ImGui::ProgressBar(float(done) / float(total), ImVec2(ImGui::GetFontSize() * 20, 0));
        ImGui::TextDisabled("%s", bulkExport.Current().c_str());
        if (ImGui::Button("Cancel"))
            bulkExport.Cancel();
    }
    else
        ImGui::TextUnformatted(incomingPackage.IsLoading() ? "Loading package..." : "Decoding XMA2 with ffmpeg...");
    ImGui::End();
}

void Workspace::DrawExtractAllDialog()
{
    if (!extractCounts)
        return;
    ImGui::OpenPopup(kExtractAllPopup);
    if (!ImGui::BeginPopupModal(kExtractAllPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    const auto text = [](const char* label, size_t count) { return std::string(label) + " (" + std::to_string(count) + ")"; };
    const std::string labels[] = {text("Textures", extractCounts->textures), text("Sounds", extractCounts->sounds),
        text("Models", extractCounts->models)};
    float column = 0;
    for (const auto& label : labels)
        column = std::max(column, ImGui::CalcTextSize(label.c_str()).x);
    column += ImGui::GetCursorPosX() + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::GetStyle().ItemSpacing.x * 2;
    auto option = [&](const std::string& label, size_t count, bool& enabled) {
        ImGui::BeginDisabled(!count);
        bool checked = enabled && count;
        if (ImGui::Checkbox(label.c_str(), &checked))
            enabled = checked;
        ImGui::EndDisabled();
        ImGui::SameLine(column);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5);
    };
    option(labels[0], extractCounts->textures, extractOptions.textures);
    int textureFormat = int(extractOptions.textureFormat);
    if (ImGui::Combo("##Texture format", &textureFormat, "PNG\0BMP\0DDS\0"))
        extractOptions.textureFormat = ImageFormat(textureFormat);
    option(labels[1], extractCounts->sounds, extractOptions.sounds);
    ImGui::TextDisabled("WAV");
    option(labels[2], extractCounts->models, extractOptions.models);
    int modelFormat = extractOptions.modelsAsObj;
    if (ImGui::Combo("##Model format", &modelFormat, "GLB\0OBJ\0"))
        extractOptions.modelsAsObj = modelFormat;
    if (extractCounts->files)
        ImGui::Checkbox(text("Mod files", extractCounts->files).c_str(), &extractOptions.files);
    ImGui::TextDisabled(extractCounts->files ? "Mod files keep the folders they have in the mod."
                                             : "Files go into textures, sounds and models folders.");

    BulkExportOptions chosen = extractOptions;
    chosen.textures &= extractCounts->textures > 0;
    chosen.sounds &= extractCounts->sounds > 0;
    chosen.models &= extractCounts->models > 0;
    chosen.files &= extractCounts->files > 0;
    ImGui::BeginDisabled(!chosen.textures && !chosen.sounds && !chosen.models && !chosen.files);
    const bool start = ImGui::Button("Choose folder...");
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool cancelled = ImGui::Button("Cancel");
    if (start)
    {
        try
        {
            const auto folder = PickFolder(window);
            if (!folder.empty())
            {
                const size_t count = bulkExport.Start(*session.package, session.Mod(), std::filesystem::u8path(folder), chosen);
                session.status = "Extracting " + std::to_string(count) + " file(s) to " + folder;
            }
        }
        catch (const std::exception& ex)
        {
            session.error = ex.what();
        }
    }
    if (start || cancelled)
    {
        extractCounts.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Workspace::DrawReplaceTextureDialog()
{
    if (!replacement)
        return;
    ImGui::OpenPopup(kReplaceTexturePopup);
    if (!ImGui::BeginPopupModal(kReplaceTexturePopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    ImGui::BeginDisabled(replacement->dds);
    ImGui::InputInt("Width", &replacement->width);
    ImGui::InputInt("Height", &replacement->height);
    ImGui::EndDisabled();
    ImGui::TextUnformatted("Encoded in the original GPU format only.");
    const bool confirmed = ImGui::Button("OK");
    ImGui::SameLine();
    const bool cancelled = ImGui::Button("Cancel");
    if (confirmed)
        ApplyTextureReplacement();
    if (confirmed || cancelled)
    {
        replacement.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Workspace::ChooseModelPicture()
{
    try
    {
        const auto path = PickOpenFile(window, "Picture", "png,jpg,jpeg,bmp,dds");
        if (!path.empty())
            modelPicture->picture = path;
    }
    catch (const std::exception& ex)
    {
        log.Add(std::string("Error: ") + ex.what());
    }
}

void Workspace::DrawModelPictureDialog()
{
    if (!modelPicture)
        return;
    ImGui::OpenPopup(kModelPicturePopup);
    if (!ImGui::BeginPopupModal(kModelPicturePopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    auto& request = *modelPicture;

    ImGui::TextUnformatted(request.model.GetName().c_str());
    ImGui::Separator();
    DialogLabel("Picture");
    if (ImGui::Button("Choose..."))
        ChooseModelPicture();
    ImGui::SameLine();
    ImGui::TextUnformatted(request.picture.empty() ? "PNG, JPEG, BMP or DDS" : FileName(request.picture).c_str());

    DialogLabel("Keep it in");
    NamedCombo("##Texture", "Choose a texture to overwrite", request.textures, request.texture);
    if (request.materials.size() > 1)
    {
        DialogLabel("Material");
        NamedCombo("##Material", "", request.materials, request.material);
    }

    DialogLabel("Fit");
    int fit = int(request.fit);
    if (ImGui::Combo("##Fit", &fit, "Fill, cut off the rest\0Whole picture, blurred sides\0"))
        request.fit = RZModelPicture::Fit(fit);
    ImGui::BeginDisabled(request.fit != RZModelPicture::Fit::Fill);
    DialogLabel("Part to keep");
    ImGui::SliderFloat("##Focus", &request.focus, 0.0f, 1.0f, "%.2f");
    ImGui::SetItemTooltip("0 keeps the top or left of the picture, 1 the bottom or right.");
    ImGui::EndDisabled();

    DialogLabel("Seen from");
    int view = int(request.view);
    if (ImGui::Combo("##View", &view, "Automatic\0Phone menu camera\0The front, as a flat board\0"))
        request.view = ModelPictureRequest::View(view);

    ImGui::Separator();
    ImGui::TextUnformatted("The chosen texture is overwritten. Nothing in this package uses the ones listed,\n"
                           "but another package might: `pkztool unused-textures` checks the others.");
    ImGui::BeginDisabled(!request.IsComplete());
    const bool confirmed = ImGui::Button("OK");
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool cancelled = ImGui::Button("Cancel");
    if (confirmed)
        ApplyModelPicture();
    if (confirmed || cancelled)
    {
        modelPicture.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Workspace::DrawErrorDialog()
{
    if (!session.error.empty())
        ImGui::OpenPopup(kErrorPopup);
    if (!ImGui::BeginPopupModal(kErrorPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 40);
    ImGui::TextUnformatted(session.error.c_str());
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Close"))
    {
        session.error.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}
