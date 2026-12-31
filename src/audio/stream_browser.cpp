#include "audio/stream_browser.h"
#include "platform/platform.h"
#include "ui/widgets.h"
#include "imgui.h"
#include <algorithm>
#include <chrono>

void StreamBrowser::Open(const std::filesystem::path& file, std::map<uint32_t, std::string> names)
{
    if (IsLoading())
        return;
    active = true;
    if (!names.empty())
        packages = std::move(names);
    if (library && file == path)
    {
        picked = selected.has_value();
        Refresh();
        return;
    }
    path = file;
    library.reset();
    matches.clear();
    selected.reset();
    filter[0] = 0;
    pending = std::async(std::launch::async, [file] { return StreamLibrary::Load(file); });
}

void StreamBrowser::Poll(std::string& status, std::string& error)
{
    if (!IsLoading() || pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try
    {
        library = pending.get();
        if (!library->languages.empty() &&
            std::find(library->languages.begin(), library->languages.end(), language) == library->languages.end())
            language = library->languages.front();
        Refresh();
        status = path.u8string() + " (" + std::to_string(library->streams.size()) + " streams)";
    }
    catch (const std::exception& ex)
    {
        active = false;
        error = ex.what();
    }
}

void StreamBrowser::Refresh()
{
    if (library)
        matches = library->Filter(filter, language, packages);
}

std::optional<RZAudioSample> StreamBrowser::TakeSample()
{
    if (!picked || !library || !selected)
        return std::nullopt;
    picked = false;
    const auto& stream = library->streams[*selected];
    auto sample = RZAudioSample::FromStream(library->file, stream.entry);
    sample.name = stream.FileName();
    return sample;
}

void StreamBrowser::DrawList(float height)
{
    if (!library)
    {
        ImGui::TextDisabled("Loading streams...");
        return;
    }
    const float comboWidth = ImGui::GetFontSize() * 7;
    ImGui::SetNextItemWidth(-comboWidth - ImGui::GetStyle().ItemSpacing.x);
    bool changed = ImGui::InputTextWithHint("##Stream search", "Search subtitles, CRCs, packages...", filter,
        sizeof(filter), ImGuiInputTextFlags_EscapeClearsAll);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(comboWidth);
    if (ImGui::BeginCombo("##Stream language", StreamLanguageName(language).c_str()))
    {
        for (const uint32_t choice : library->languages)
            if (ImGui::Selectable(StreamLanguageName(choice).c_str(), choice == language))
            {
                language = choice;
                changed = true;
            }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Language");
    if (changed)
        Refresh();
    ImGui::TextDisabled("%zu streams", matches.size());

    const float top = ImGui::GetFrameHeight() + ImGui::GetTextLineHeight();
    ImGui::BeginChild("Stream list", ImVec2(0, std::max(1.0f, height - top)), ImGuiChildFlags_Borders);
    if (changed)
        ImGui::SetScrollY(0);
    ImGuiListClipper clipper;
    clipper.Begin(int(matches.size()));
    while (clipper.Step())
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
        {
            const size_t index = matches[size_t(row)];
            const std::string label = library->streams[index].Label(language);
            ImGui::PushID(int(index));
            if (ImGui::Selectable("##Stream", selected == index))
            {
                selected = index;
                picked = true;
            }
            ImGui::SetItemTooltip("%s", label.c_str());
            ImGui::SameLine(0, 0);
            ImGui::TextUnformatted(label.c_str());
            ImGui::PopID();
        }
    ImGui::EndChild();
}

void StreamBrowser::DrawTitle() const
{
    if (!library || !selected)
    {
        PanelTitle("Inspector");
        return;
    }
    SelectableText("##Stream title", library->streams[*selected].FileName());
    ImGui::SameLine();
    ImGui::TextDisabled("Stream");
    ImGui::Separator();
}

void StreamBrowser::DrawFields() const
{
    if (!library || !selected)
        return;
    const auto& stream = library->streams[*selected];
    FieldRow("crc", HexString(stream.entry.crc));
    std::string names;
    for (const uint32_t choice : library->languages)
        if (stream.languages == choice || (stream.languages != StreamLibrary::kShared && (stream.languages & choice) &&
                                              choice != StreamLibrary::kShared))
            names += (names.empty() ? "" : ", ") + StreamLanguageName(choice);
    FieldRow("languages", names);
    FieldRow("offset", HexString(stream.entry.offset));
    FieldRow("size", std::to_string(stream.entry.waveSize));
    for (const uint32_t id : stream.packages)
    {
        const auto name = packages.find(id);
        FieldRow("package", name == packages.end() ? std::to_string(id) : name->second);
    }
}

void StreamBrowser::DrawSubtitles() const
{
    if (!library || !selected)
        return;
    for (const auto& subtitle : library->streams[*selected].subtitles)
        FieldRow(StreamLanguageName(1u << subtitle.language).c_str(), subtitle.text);
}
