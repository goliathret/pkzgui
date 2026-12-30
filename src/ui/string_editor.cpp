#include "ui/string_editor.h"
#include "ui/widgets.h"
#include "misc/cpp/imgui_stdlib.h"

void StringEditor::Update(const PackageSession& session)
{
    const auto key = SelectionKey::Of(session);
    if (key == shown)
        return;
    const bool sameSelection = key.SameChunk(shown);
    shown = key;
    table = nullptr;
    rows.clear();
    error.clear();
    if (!sameSelection)
    {
        selected = -1;
        draft.clear();
    }
    try
    {
        table = SelectedStringTable(session);
        if (!table)
            return;
        const auto strings = ReadStringTable(*table);
        for (size_t i = 0; i < strings.entries.size(); ++i)
        {
            const auto& entry = strings.entries[i];
            for (size_t j = 0; j < entry.subs.size(); ++j)
            {
                std::string label = HexString(entry.nameCRC);
                if (entry.subs.size() > 1)
                    label += " [" + std::to_string(j + 1) + "]";
                rows.push_back({i, j, std::move(label), RZStringTable::ToUtf8(entry.subs[j].text)});
            }
        }
        if (selected < 0 && !rows.empty())
            selected = 0;
        if (selected >= 0 && size_t(selected) < rows.size())
            draft = rows[selected].text;
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
    }
}

void StringEditor::Draw(PackageSession& session)
{
    ImGui::SeparatorText("String table");
    if (!error.empty() || rows.empty())
    {
        ImGui::TextWrapped("%s", error.empty() ? "This table has no strings." : error.c_str());
        return;
    }
    ImGui::BeginChild("Strings", ImVec2(0, ImGui::GetContentRegionAvail().y * 0.55f), ImGuiChildFlags_Borders);
    ImGuiListClipper clipper;
    clipper.Begin(int(rows.size()));
    while (clipper.Step())
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
        {
            const auto& row = rows[i];
            ImGui::PushID(i);
            if (ImGui::Selectable(row.label.c_str(), selected == i))
            {
                selected = i;
                draft = row.text;
            }
            ImGui::SameLine();
            const auto newline = row.text.find_first_of("\r\n");
            ImGui::TextUnformatted(row.text.data(), row.text.data() + std::min(newline, row.text.size()));
            ImGui::PopID();
        }
    ImGui::EndChild();
    if (selected < 0 || size_t(selected) >= rows.size())
        return;
    ImGui::TextUnformatted(rows[selected].label.c_str());
    ImGui::InputTextMultiline("##String value", &draft, ImVec2(-1, -ImGui::GetFrameHeightWithSpacing()));
    ImGui::BeginDisabled(draft == rows[selected].text);
    if (ImGui::Button("Apply string"))
    {
        const auto& row = rows[selected];
        try { EditString(session, row.entry, row.sub, draft); }
        catch (const std::exception& ex) { session.error = ex.what(); }
    }
    ImGui::EndDisabled();
}
