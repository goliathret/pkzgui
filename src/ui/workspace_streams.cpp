#include "ui/workspace.h"
#include "platform/platform.h"
#include <algorithm>

std::map<uint32_t, std::string> Workspace::CatalogNames() const
{
    std::map<uint32_t, std::string> names;
    const auto add = [&](const PackageSession& pack) {
        const auto* chunk = pack.package ? pack.package->FindChunk(Gen_PackagesInfo) : nullptr;
        if (!chunk || !names.empty())
            return;
        try
        {
            for (const auto& [id, entry] : PackageCatalog::Read(*chunk).entries)
                names[id] = entry.name;
        }
        catch (const std::exception&)
        {
        }
    };
    add(session);
    for (size_t i = 0; i < packages.size(); ++i)
        add(PackageAt(i));
    return names;
}

void Workspace::BrowseStreams(std::filesystem::path path)
{
    if (path.empty())
        path = RZAudioStreams::FindFile(std::filesystem::u8path(session.path));
    if (path.empty())
        path = std::filesystem::u8path(PickOpenFile(window, "Audio streams", "dat"));
    if (path.empty())
        return;
    player.Stop();
    audio.reset();
    audioError.clear();
    streamBrowser.Open(path, CatalogNames());
}

void Workspace::CloseStreams()
{
    streamBrowser.Close();
    refreshed = {nullptr, nullptr, UINT64_MAX};
}

void Workspace::PollStreams()
{
    try
    {
        if (auto sample = streamBrowser.TakeSample())
        {
            player.Stop();
            audioError.clear();
            audio = std::move(*sample);
        }
    }
    catch (const std::exception& ex)
    {
        player.Stop();
        audio.reset();
        audioError = ex.what();
    }
}

void Workspace::DrawStreams()
{
    ImGui::SeparatorText("Audio streams");
    const float previewHeight = streamBrowser.HasSelection() ? ImGui::GetFontSize() * 14 : 0;
    const float footer = ImGui::GetFrameHeight();
    streamBrowser.DrawList(ImGui::GetContentRegionAvail().y - previewHeight - footer);
    PollStreams();
    if (ImGui::SmallButton("Close streams"))
        CloseStreams();
    if (audio)
        Execute(DrawAudioPreview(*audio, player));
    else if (!audioError.empty())
        ImGui::TextWrapped("%s", audioError.c_str());
}

void Workspace::DrawStreamFields()
{
    if (!streamBrowser.HasSelection())
    {
        ImGui::TextDisabled("Select a stream to inspect it.");
        return;
    }
    if (InspectorSection("Stream") && BeginFieldTable("Stream"))
    {
        streamBrowser.DrawFields();
        EndFieldTable();
    }
    if (InspectorSection("Subtitles") && BeginFieldTable("Subtitles"))
    {
        streamBrowser.DrawSubtitles();
        EndFieldTable();
    }
    if (audio && InspectorSection("Audio") && BeginFieldTable("Audio"))
    {
        DrawAudioFields(*audio);
        EndFieldTable();
    }
}
