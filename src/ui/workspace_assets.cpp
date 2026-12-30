#include "ui/workspace.h"
#include <algorithm>
#include <unordered_set>

namespace
{
const CMChunk* OwningResource(const PKPackage& package, const CMChunk& chunk)
{
    return package.FindChunkIf([&](const CMChunk& candidate) {
        return candidate.GetMaskedID() == GenSub_Resource &&
               (&candidate == &chunk || candidate.FindDescendantIf([&](const CMChunk& child) { return &child == &chunk; }));
    });
}

std::string ReferenceType(ResourceReference reference)
{
    auto name = ToString(static_cast<CMResourceType>(reference.type));
    constexpr char prefix[] = "kCMResourceType_";
    if (name.rfind(prefix, 0) == 0)
        return name.substr(sizeof(prefix) - 1);
    return name.rfind("Unknown(", 0) == 0 ? "Type " + HexString(reference.type) : name;
}

std::string NodeName(const RZParamGraph::Node& node)
{
    return node.name.empty() ? HexString(node.crc) : node.name;
}
}

void Workspace::RefreshAssetReferences(bool selectionChanged, const std::vector<const PKPackage*>& dependencies)
{
    if (selectionChanged)
    {
        assetReferences.clear();
        referenceError.clear();
        const auto* chunk = session.selected;
        const auto* owner = chunk && resource ? OwningResource(*session.package, *chunk) : nullptr;
        const CMChunk* graph = chunk && RZParamGraph::Matches(*chunk) ? chunk : nullptr;
        if (!graph && owner)
            graph = owner->FindDescendantIf(RZParamGraph::Matches);
        if (graph != shownGraph || (graph && graphRevision != session.revision))
        {
            shownGraph = graph;
            graphRevision = session.revision;
            paramGraph.reset();
            graphError.clear();
            graphNode = 0;
            if (graph)
                try { paramGraph = RZParamGraph::Load(*graph); }
                catch (const std::exception& e) { graphError = e.what(); }
        }
        const auto* cue = chunk && chunk->GetMaskedID() == Anim_Cue ? chunk : owner ? owner->FindChild(Anim_Cue) : nullptr;
        showAnimCue = cue != nullptr;
        cueError.clear();
        cueEntries.clear();
        if (cue)
            try { cueEntries = ReadAnimCue(*cue); }
            catch (const std::exception& e) { cueError = e.what(); }

        const auto* refs = chunk && chunk->GetMaskedID() == GenSub_RefResourceArray ? chunk :
            owner ? owner->FindChild(GenSub_RefResourceArray) : nullptr;
        if (refs)
            try { assetReferences = ReadResourceReferences(*refs); }
            catch (const std::exception& e) { referenceError = e.what(); }
        if (chunk && chunk->GetMaskedID() != GenSub_RefResourceArray)
        {
            std::unordered_set<uint64_t> seen;
            for (const auto& reference : assetReferences)
                seen.insert(reference.Key());
            const auto add = [&](ResourceReference reference) {
                if (reference.type && reference.crc && reference.crc != UINT32_MAX && seen.insert(reference.Key()).second)
                    assetReferences.push_back(reference);
            };
            for (const auto& entry : cueEntries)
                add(entry.Reference());
            if (modelPreview.IsActive())
            {
                for (const auto& reference : modelPreview.TextureReferences())
                    add(reference);
                add({kCMResourceType_Hierarchy, modelPreview.AnimationHierarchyCRC()});
            }
        }
    }
    assetLocations = session.package && !assetReferences.empty()
        ? ResolveResources(*session.package, dependencies, assetReferences, resource ? &*resource : nullptr)
        : ResourceLocations{};
}

void Workspace::OpenAssetLink(const PKPackage& package, const CMChunk& chunk)
{
    for (size_t i = 0; i < packages.size(); ++i)
    {
        const auto& target = PackageAt(i);
        if (target.package.get() == &package)
        {
            pendingAssetLink = SelectionKey{&package, &chunk, target.revision};
            return;
        }
    }
}

void Workspace::NavigateAssetLink()
{
    if (!pendingAssetLink || !IsReady())
        return;
    const auto link = *pendingAssetLink;
    pendingAssetLink.reset();
    for (size_t i = 0; i < packages.size(); ++i)
    {
        const auto& target = PackageAt(i);
        if (target.package.get() != link.package || target.revision != link.revision)
            continue;
        FocusPackage(i);
        session.selected = link.chunk;
        searchText[0] = 0;
        followResult = -1;
        tree.reveal = true;
        return;
    }
}

std::vector<MissingResource> Workspace::MissingAssetReferences() const
{
    std::vector<MissingResource> needs;
    std::unordered_set<uint64_t> seen;
    for (const auto& reference : assetReferences)
        if (const auto found = assetLocations.find(reference.Key());
            found != assetLocations.end() && !found->second && seen.insert(reference.Key()).second)
        {
            const auto name = modelPreview.IsActive() && reference.type == kCMResourceType_Texture
                ? modelPreview.TextureSourceName(reference.crc) : std::string{};
            needs.push_back({reference.type, reference.crc, name.empty() ? ReferenceType(reference) : name});
        }
    return needs;
}

void Workspace::DrawAssetReferences()
{
    if (assetReferences.empty() && referenceError.empty())
        return;
    const auto unresolved = std::count_if(assetLocations.begin(), assetLocations.end(),
        [](const auto& item) { return !item.second; });
    auto title = "Asset references (" + std::to_string(assetReferences.size());
    if (unresolved)
        title += ", " + std::to_string(unresolved) + " unresolved";
    title += ")###Asset references";
    if (!InspectorSection(title.c_str(), true))
        return;
    if (!referenceError.empty())
    {
        ImGui::TextWrapped("%s", referenceError.c_str());
        return;
    }
    if (unresolved && ImGui::SmallButton("Open another package..."))
        dependencyDialog = DependencyDialog::References;
    const float height = std::min(9.f, float(assetReferences.size()) + 1.f) * ImGui::GetTextLineHeightWithSpacing();
    if (!ImGui::BeginTable("Asset reference table", 2, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg, ImVec2(0, height)))
        return;
    ImGui::TableSetupColumn("Resource");
    ImGui::TableSetupColumn("Type");
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableHeadersRow();
    ImGuiListClipper clipper;
    clipper.Begin(int(assetReferences.size()));
    while (clipper.Step())
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
        {
            const auto reference = assetReferences[size_t(i)];
            const auto found = assetLocations.find(reference.Key());
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (found != assetLocations.end() && found->second)
            {
                const auto& target = found->second;
                const CMChunkResourceHeader header(*target.header);
                const auto name = header.GetName().empty() ? HexString(reference.crc) : header.GetName();
                if (ImGui::TextLink(name.c_str()))
                    OpenAssetLink(*target.package, *target.chunk);
                if (ImGui::BeginItemTooltip())
                {
                    for (size_t slot = 0; slot < packages.size(); ++slot)
                        if (const auto& pack = PackageAt(slot); pack.package.get() == target.package)
                        {
                            const auto name = std::filesystem::u8path(pack.path).filename().u8string();
                            ImGui::TextUnformatted(name.c_str());
                            ImGui::TextDisabled("%s", packages[slot].title.c_str());
                            break;
                        }
                    ImGui::TextUnformatted(HexString(reference.crc).c_str());
                    ImGui::EndTooltip();
                }
            }
            else
            {
                const auto crc = HexString(reference.crc);
                const auto name = modelPreview.IsActive() && reference.type == kCMResourceType_Texture
                    ? modelPreview.TextureSourceName(reference.crc) : std::string{};
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                SelectableText("##Reference", name.empty() ? crc : name, false);
                ImGui::PopStyleColor();
                ImGui::SetItemTooltip("%s  %s", crc.c_str(),
                    found == assetLocations.end() ? "Empty reference" : "No matching resource in the open packages");
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(ReferenceType(reference).c_str());
            ImGui::PopID();
        }
    ImGui::EndTable();
}

void Workspace::DrawParamGraph()
{
    const auto type = shownGraph->GetMaskedID();
    ImGui::SeparatorText(type == ParamTree ? "Parameter tree" : type == Graph3D ? "3D graph" : "Parameter graph");
    if (!paramGraph)
    {
        ImGui::TextWrapped("%s", graphError.c_str());
        return;
    }
    const auto& graph = *paramGraph;
    if (graph.kind == RZParamGraph::Kind::Tree)
        ImGui::Text("%zu nodes", graph.nodes.size());
    else
        ImGui::Text("%zu nodes, %zu edges", graph.nodes.size(), graph.edges.size());
    if (graph.nodes.empty())
        return;

    const float listHeight = std::min(8.f, float(graph.nodes.size())) * ImGui::GetTextLineHeightWithSpacing();
    if (ImGui::BeginListBox("##Graph nodes", ImVec2(-1, listHeight + ImGui::GetStyle().FramePadding.y * 2)))
    {
        ImGuiListClipper clipper;
        clipper.Begin(int(graph.nodes.size()));
        while (clipper.Step())
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
            {
                ImGui::PushID(i);
                if (ImGui::Selectable(NodeName(graph.nodes[size_t(i)]).c_str(), graphNode == size_t(i)))
                    graphNode = size_t(i);
                ImGui::PopID();
            }
        ImGui::EndListBox();
    }
    const auto& node = graph.nodes[graphNode];
    SelectableText("##Graph node", NodeName(node) + "  " + HexString(node.crc));
    if (const auto* block = graph.Parameter(node.parameter))
        if (ImGui::TextLink("Open node parameter block"))
            OpenAssetLink(*session.package, *block);

    if (graph.kind == RZParamGraph::Kind::Spatial)
    {
        ImGui::Text("Position  %.3f, %.3f, %.3f", node.position[0], node.position[1], node.position[2]);
        if (ImGui::TreeNode("Rotation matrix"))
        {
            for (size_t row = 0; row < 9; row += 3)
                ImGui::Text("%8.3f %8.3f %8.3f", node.rotation[row], node.rotation[row + 1], node.rotation[row + 2]);
            ImGui::TreePop();
        }
    }
    if (graph.kind == RZParamGraph::Kind::Tree)
    {
        constexpr const char* labels[] = {"Parent", "First child", "Next sibling", "Previous sibling"};
        for (size_t i = 0; i < node.relatives.size(); ++i)
            if (const auto relative = node.relatives[i]; relative != RZParamGraph::kNone)
            {
                ImGui::PushID(int(i));
                ImGui::TextUnformatted(labels[i]);
                ImGui::SameLine();
                if (ImGui::TextLink(NodeName(graph.nodes[relative]).c_str()))
                    graphNode = relative;
                ImGui::PopID();
            }
    }
    if (!node.edgeCount)
        return;
    ImGui::SeparatorText("Outgoing edges");
    size_t next = graphNode;
    for (size_t i = 0; i < node.edgeCount; ++i)
    {
        const auto& edge = graph.edges[node.firstEdge + i];
        ImGui::PushID(int(i));
        const auto name = NodeName(graph.nodes[edge.target]);
        if (ImGui::TextLink(name.c_str()))
            next = edge.target;
        if (!edge.name.empty())
        {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", edge.name.c_str());
        }
        if (const auto* block = graph.Parameter(edge.parameter))
        {
            ImGui::SameLine();
            if (ImGui::TextLink("Parameters"))
                OpenAssetLink(*session.package, *block);
        }
        ImGui::PopID();
    }
    graphNode = next;
}


void Workspace::DrawAnimCue()
{
    ImGui::SeparatorText("Animation cue");
    if (!cueError.empty())
    {
        ImGui::TextWrapped("%s", cueError.c_str());
        return;
    }
    if (cueEntries.empty())
    {
        ImGui::TextDisabled("No cue entries");
        return;
    }
    if (!ImGui::BeginTable("Cue entries", 3, ImGuiTableFlags_RowBg))
        return;
    ImGui::TableSetupColumn("Animation");
    ImGui::TableSetupColumn("Kind");
    ImGui::TableSetupColumn("Weight", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();
    for (size_t i = 0; i < cueEntries.size(); ++i)
    {
        const auto& entry = cueEntries[i];
        const auto reference = entry.Reference();
        const auto target = assetLocations.find(reference.Key());
        ImGui::PushID(int(i));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (target != assetLocations.end() && target->second)
        {
            const auto& found = target->second;
            if (ImGui::TextLink(CMChunkResourceHeader(*found.header).GetName().c_str()))
                OpenAssetLink(*found.package, *found.chunk);
        }
        else
            ImGui::TextDisabled("%s", HexString(entry.crc).c_str());
        ImGui::TableNextColumn();
        const auto kind = reference.type ? ReferenceType(reference) : std::to_string(entry.kind);
        ImGui::TextUnformatted(kind.c_str());
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", entry.weight);
        ImGui::PopID();
    }
    ImGui::EndTable();
}
