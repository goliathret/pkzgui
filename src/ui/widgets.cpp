#include "ui/widgets.h"
#include "package/package_search.h"
#include <algorithm>
#include <cstdio>
#include <utility>

namespace
{
    bool FindChunkPath(const CMChunk& chunk, const CMChunk* selected, std::vector<const CMChunk*>& path)
    {
        path.push_back(&chunk);
        if (&chunk == selected)
            return true;
        for (const auto& child : chunk.children)
            if (FindChunkPath(child, selected, path))
                return true;
        path.pop_back();
        return false;
    }

    void DrawChunk(const CMChunk& chunk, const CMChunk* parent, const CMChunk*& selected, ChunkSorter& sorter,
                   ChunkTree& tree, const std::vector<const CMChunk*>& revealPath)
    {
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick;
        if (chunk.children.empty())
            flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (!parent)
            flags |= ImGuiTreeNodeFlags_DefaultOpen;
        if (&chunk == selected)
            flags |= ImGuiTreeNodeFlags_Selected;

        if (std::find(revealPath.begin(), revealPath.end(), &chunk) != revealPath.end())
            ImGui::SetNextItemOpen(true);
        else if (&chunk == tree.toggle)
            ImGui::SetNextItemOpen(tree.toggleOpen);
        const bool open = ImGui::TreeNodeEx(&chunk, flags, "%s", PackageChunkLabel(chunk).c_str());
        tree.rows.push_back({&chunk, parent, open && !chunk.children.empty()});
        if (&chunk == selected && !revealPath.empty())
            ImGui::SetScrollHereY(0.5f);
        else if (&chunk == selected && tree.follow)
            KeepItemVisible();
        if (ImGui::IsItemClicked())
            selected = &chunk;
        if (!open || chunk.children.empty())
            return;
        for (const CMChunk* child : sorter.Children(&chunk))
            DrawChunk(*child, &chunk, selected, sorter, tree, revealPath);
        ImGui::TreePop();
    }
}

void Splitter(const char* id, const ImVec2& size, SplitAxis axis, float& value, float direction)
{
    const bool horizontal = axis == SplitAxis::Horizontal;
    ImGui::InvisibleButton(id, size);
    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
        ImGui::SetMouseCursor(horizontal ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
    if (ImGui::IsItemActive())
        value += direction * (horizontal ? ImGui::GetIO().MouseDelta.x : ImGui::GetIO().MouseDelta.y);
}

bool BeginPanel(const char* id, const ImVec2& size, ImGuiWindowFlags flags)
{
    return ImGui::BeginChild(id, size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding, flags);
}

void PanelTitle(const char* title)
{
    ImGui::TextUnformatted(title);
    ImGui::Separator();
}

std::string HexString(uint64_t value)
{
    char text[32];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

bool BeginFieldTable()
{
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoBordersInBody |
        ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit;
    if (!ImGui::BeginTable("Field table##single-line", 4, flags))
        return false;
    for (const char* column : {"Name", "Offset", "Type", "Value"})
        ImGui::TableSetupColumn(column, ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableHeadersRow();
    return true;
}

void EndFieldTable()
{
    ImGui::EndTable();
}

void FieldRow(const char* name, const char* type, const std::string& value)
{
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::TextUnformatted(name);
    ImGui::SetItemTooltip("%s", name);
    ImGui::TableSetColumnIndex(2);
    ImGui::TextUnformatted(type);
    ImGui::TableSetColumnIndex(3);
    ImGui::TextUnformatted(value.c_str());
    ImGui::SetItemTooltip("%s", value.c_str());
}

void KeepItemVisible()
{
    const ImGuiStyle& style = ImGui::GetStyle();
    const float scroll = ImGui::GetScrollY();
    const float top = ImGui::GetItemRectMin().y - ImGui::GetWindowPos().y + scroll - style.ItemSpacing.y;
    const float bottom = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y + scroll + style.ItemSpacing.y;
    const float height = ImGui::GetWindowHeight() - (ImGui::GetScrollMaxX() > 0 ? style.ScrollbarSize : 0.0f);
    if (top < scroll)
        ImGui::SetScrollY(top);
    else if (bottom > scroll + height)
        ImGui::SetScrollY(bottom - height);
}

void DrawChunkTree(const PKPackage& package, const CMChunk*& selected, ChunkSorter& sorter, ChunkTree& tree)
{
    std::vector<const CMChunk*> path;
    if (tree.reveal)
        for (const auto& root : package.rootChunks)
            if (FindChunkPath(root, selected, path))
                break;
    tree.rows.clear();
    for (const CMChunk* root : sorter.Children(nullptr))
        DrawChunk(*root, nullptr, selected, sorter, tree, path);
    tree.toggle = nullptr;
    tree.reveal = tree.follow = false;
}

void DebugLog::Add(std::string message)
{
    messages.push_back(std::move(message));
    if (messages.size() > kCapacity)
        messages.pop_front();
    changed = true;
}

void DebugLog::Draw()
{
    const bool following = ImGui::GetScrollY() >= ImGui::GetScrollMaxY();
    PanelTitle("Debug log");
    for (const std::string& message : messages)
        ImGui::TextWrapped("%s", message.c_str());
    if (changed && following)
        ImGui::SetScrollHereY(1);
    changed = false;
}
