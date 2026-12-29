#include "ui/widgets.h"
#include "package/package_search.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <utility>

namespace
{
    void DrawReadOnlyText(const char* label, const std::string& text, ImVec2 size)
    {
        const auto id = ImGui::GetID(label);
        const auto* before = ImGui::GetInputTextState(id);
        const int previousStart = before ? before->GetSelectionStart() : 0;
        const int previousEnd = before ? before->GetSelectionEnd() : 0;

        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
        constexpr auto flags = ImGuiInputTextFlags_ReadOnly;
        // Dear ImGui's read-only input reads the supplied buffer without editing it.
        auto* buffer = const_cast<char*>(text.c_str());
        if (size.y)
            ImGui::InputTextMultiline(label, buffer, text.size() + 1, size, flags | ImGuiInputTextFlags_WordWrap);
        else
        {
            ImGui::SetNextItemWidth(size.x);
            ImGui::InputText(label, buffer, text.size() + 1, flags);
        }
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();

        const auto* state = ImGui::GetInputTextState(id);
        if (!state || ImGui::GetActiveID() != id || !state->HasSelection())
            return;
        const int start = state->GetSelectionStart(), end = state->GetSelectionEnd();
        const bool released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
        const bool keyboardSelection = !ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
            (start != previousStart || end != previousEnd);
        const auto first = static_cast<size_t>(std::min(start, end));
        const auto last = static_cast<size_t>(std::max(start, end));
        if ((released || keyboardSelection) && first < last && last <= text.size())
            ImGui::SetClipboardText(text.substr(first, last - first).c_str());
    }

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

    void DrawChunk(PackageSession& session, const CMChunk& chunk, const CMChunk* parent, ChunkSorter& sorter,
                   ChunkTree& tree, const std::vector<const CMChunk*>& revealPath)
    {
        const CMChunk*& selected = session.selected;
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
        const bool open = ImGui::TreeNodeEx(&chunk, flags, "%s", PackageChunkLabel(chunk, session.Mod()).c_str());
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
            DrawChunk(session, *child, &chunk, sorter, tree, revealPath);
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

void SelectableText(const char* id, const std::string& text, bool wrap)
{
    if (text.empty())
    {
        ImGui::TextUnformatted("");
        return;
    }
    const float available = std::max(1.f, ImGui::GetContentRegionAvail().x);
    const float textWidth = ImGui::CalcTextSize(text.c_str()).x + 1;
    const bool multiline = wrap && (textWidth > available || text.find('\n') != std::string::npos);
    const float wrapWidth = std::max(1.f, available - ImGui::GetStyle().ScrollbarSize);
    const float height = multiline ? ImGui::CalcTextSize(text.c_str(), nullptr, false, wrapWidth).y + 1 : 0;
    ImGui::PushID(text.c_str());
    DrawReadOnlyText(id, text, ImVec2(multiline ? available : std::min(available, textWidth), height));
    ImGui::PopID();
}

std::string HexString(uint64_t value)
{
    char text[32];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

bool InspectorSection(const char* label, bool defaultOpen)
{
    ImGui::Spacing();
    return ImGui::CollapsingHeader(label, defaultOpen ? ImGuiTreeNodeFlags_DefaultOpen : 0);
}

bool BeginFieldTable(const char* id)
{
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
        ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX;
    if (!ImGui::BeginTable(id, 2, flags))
        return false;
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 7.5f);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
    return true;
}

void EndFieldTable()
{
    ImGui::EndTable();
}

void FieldRow(const char* name, const std::string& value)
{
    ImGui::TableNextRow();
    ImGui::PushID(ImGui::TableGetRowIndex());
    ImGui::TableSetColumnIndex(0);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    SelectableText("##Field name", name);
    ImGui::PopStyleColor();
    ImGui::TableSetColumnIndex(1);
    SelectableText("##Value", value);
    if (ImGui::BeginPopupContextItem("##Copy value"))
    {
        if (ImGui::MenuItem("Copy value"))
            ImGui::SetClipboardText(value.c_str());
        ImGui::EndPopup();
    }
    ImGui::PopID();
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

void DrawChunkTree(PackageSession& session, ChunkSorter& sorter, ChunkTree& tree)
{
    std::vector<const CMChunk*> path;
    if (tree.reveal)
        for (const auto& root : session.package->rootChunks)
            if (FindChunkPath(root, session.selected, path))
                break;
    tree.rows.clear();
    for (const CMChunk* root : sorter.Children(nullptr))
        DrawChunk(session, *root, nullptr, sorter, tree, path);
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
    PanelTitle("Debug log");
    constexpr auto label = "##Log text";
    const auto id = ImGui::GetID(label);
    const auto* parent = ImGui::GetCurrentWindow();
    auto& windows = ImGui::GetCurrentContext()->Windows;
    const auto findInput = [&]() -> ImGuiWindow* {
        for (auto* window : windows)
            if (window->ParentWindow == parent && window->ChildId == id)
                return window;
        return nullptr;
    };
    auto* input = findInput();
    auto* state = ImGui::GetInputTextState(id);
    const bool active = ImGui::GetActiveID() == id;
    const bool selecting = active && (ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
                                    ImGui::IsMouseReleased(ImGuiMouseButton_Left));
    const bool following = (!input || input->Scroll.y >= input->ScrollMax.y) &&
        !(active && state && state->HasSelection());
    const bool updated = changed && !selecting;
    if (updated)
    {
        std::string next;
        for (auto message = messages.begin(); message != messages.end(); ++message)
        {
            if (message != messages.begin())
                next += '\n';
            next += *message;
        }
        if (active && state && next.compare(0, text.size(), text) != 0)
            state->ReloadUserBufAndMoveToEnd();
        text = std::move(next);
        changed = false;
    }
    DrawReadOnlyText(label, text, ImVec2(-FLT_MIN, -FLT_MIN));
    if (updated && following)
        if (auto* view = input ? input : findInput())
            ImGui::SetScrollY(view, view->DC.CursorMaxPos.y - view->DC.CursorStartPos.y);
}
