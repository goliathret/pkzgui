#include "ui/workspace.h"
#include "platform/platform.h"
#include <algorithm>
#include <thread>

namespace
{
    constexpr const char* kExtractStreamsPopup = "Extract streams";
}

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
    ImGui::SameLine();
    ImGui::BeginDisabled(!IsReady() || !streamBrowser.Library());
    if (ImGui::SmallButton("Extract all..."))
        choosingStreams = true;
    ImGui::EndDisabled();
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

void Workspace::DrawExtractStreamsDialog()
{
    if (!choosingStreams)
        return;
    ImGui::OpenPopup(kExtractStreamsPopup);
    if (!ImGui::BeginPopupModal(kExtractStreamsPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    const auto& library = *streamBrowser.Library();
    const auto& listed = streamBrowser.Listed();
    const bool canRepack = library.file.IsLittleEndian();
    std::vector<size_t> all(library.streams.size());
    for (size_t i = 0; i < all.size(); ++i)
        all[i] = i;

    const std::string everything = "Everything, in every language (" + std::to_string(all.size()) + ")";
    const std::string onlyListed = "Only the streams in the list (" + std::to_string(listed.size()) + ")";
    if (ImGui::RadioButton(everything.c_str(), !streamOptions.listedOnly))
        streamOptions.listedOnly = false;
    if (ImGui::RadioButton(onlyListed.c_str(), streamOptions.listedOnly))
        streamOptions.listedOnly = true;
    ImGui::Checkbox("Subtitles (TSV)", &streamOptions.subtitles);
    if (canRepack)
    {
        int format = streamOptions.ogg;
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
        if (ImGui::Combo("##Stream format", &format, "WAV\0OGG, as the game has it\0"))
            streamOptions.ogg = format != 0;
    }
    const auto& selection = streamOptions.listedOnly ? listed : all;
    if (canRepack)
        ImGui::TextDisabled("About %.1f GB. Files go into a folder for each language.",
            double(EstimateStreamExport(library, selection, streamOptions.ogg)) / 1e9);
    else
        ImGui::TextDisabled("Files go into a folder for each language.");

    ImGui::BeginDisabled(selection.empty());
    const bool start = ImGui::Button("Choose folder...");
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool cancelled = ImGui::Button("Cancel");
    if (start)
        ExtractStreams(selection);
    if (start || cancelled)
    {
        choosingStreams = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Workspace::ExtractStreams(const std::vector<size_t>& selection)
{
    constexpr size_t kMostWorkers = 6;
    try
    {
        const auto folder = PickFolder(window);
        if (folder.empty())
            return;
        const auto& library = *streamBrowser.Library();
        const auto path = std::filesystem::u8path(folder);
        if (std::filesystem::space(path).available < EstimateStreamExport(library, selection, streamOptions.ogg))
            throw std::runtime_error("There is not enough free space in " + folder);
        const size_t workers = std::clamp<size_t>(std::thread::hardware_concurrency() / 2, 1, kMostWorkers);
        const size_t count = bulkExport.Start(
            StreamExportJobs(library, selection, streamBrowser.Packages(), path, streamOptions), workers);
        session.status = "Extracting " + std::to_string(count) + " file(s) to " + folder;
    }
    catch (const std::exception& ex)
    {
        session.error = ex.what();
    }
}
