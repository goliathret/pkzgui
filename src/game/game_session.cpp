#include "game/game_session.h"
#include "platform/platform.h"
#include "ui/widgets.h"
#include "imgui.h"
#include <algorithm>

namespace
{
    std::filesystem::path DataDirectory(const std::string& path)
    {
        const auto root = std::filesystem::u8path(path);
        std::error_code error;
        for (const auto& candidate : {root / "Data", root / "game" / "Data"})
            if (std::filesystem::is_directory(candidate, error))
                return candidate;
        return root.filename() == "Data" ? root : root / "Data";
    }
}

GameSession::GameSession(GLFWwindow* window, GameEntry entry)
    : entry(std::move(entry)), workspace(window), dataDirectory(DataDirectory(this->entry.path))
{
    RefreshDataFiles();
    if (!mainPath.empty())
        workspace.Open(mainPath.u8string());
}

void GameSession::RefreshDataFiles()
{
    dataFiles.clear();
    mainPath.clear();
    std::error_code error;
    for (auto entry = std::filesystem::recursive_directory_iterator(dataDirectory, error);
         !error && entry != std::filesystem::recursive_directory_iterator(); entry.increment(error))
    {
        std::error_code fileError;
        if (!entry->is_regular_file(fileError))
            continue;
        const auto& path = entry->path();
        const auto ext = Lowercase(path.extension().u8string());
        const bool isMacMetadata = path.filename().u8string().rfind("._", 0) == 0;
        if (isMacMetadata || (ext != ".pkz" && ext != ".pak"))
            continue;
        dataFiles.push_back(path.u8string());
    }
    std::sort(dataFiles.begin(), dataFiles.end());
    mainPath = FindCatalogPackage(dataDirectory, "Main");
    if (mainPath.empty())
        mainPath = FindCatalogPackage(dataDirectory, "main");
    streamsPath = RZAudioStreams::FindFile(dataDirectory / "Main.pkz");
}

void GameSession::Draw()
{
    const auto* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("GameSession", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    DrawHeader();
    const auto available = ImGui::GetContentRegionAvail();
    dataPanelWidth = std::clamp(dataPanelWidth, 160.0f, std::max(160.0f, available.x * .4f));
    ImGui::BeginChild("GameWorkspace", ImVec2(std::max(1.0f, available.x - dataPanelWidth - 4.0f), available.y));
    workspace.DrawEmbedded();
    ImGui::EndChild();
    ImGui::SameLine(0, 0);
    Splitter("Data splitter", ImVec2(4.0f, available.y), SplitAxis::Horizontal, dataPanelWidth, -1.0f);
    ImGui::SameLine(0, 0);
    DrawDataPanel(dataPanelWidth, available.y);

    ImGui::End();
    ImGui::PopStyleVar();
}

void GameSession::DrawHeader()
{
    ImGui::BeginChild("GameHeader", ImVec2(0, ImGui::GetFrameHeight() * 1.6f), ImGuiChildFlags_Borders);
    const bool edited = workspace.HasUnsavedPackages();
    ImGui::BeginDisabled(edited);
    if (ImGui::Button("Back"))
        wantsClose = true;
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && edited)
        ImGui::SetTooltip("Save your edited packages before returning to games.");
    ImGui::SameLine();
    ImGui::BeginDisabled(mainPath.empty() || !workspace.IsReady());
    if (ImGui::Button("Package catalog") && !workspace.ShowPackageCatalog())
        workspace.Open(mainPath.u8string());
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(streamsPath.empty() || !workspace.IsReady());
    if (ImGui::Button("Audio streams"))
        workspace.BrowseStreams(streamsPath);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::Text("%s  [%s]", entry.title.c_str(), PlatformLabel(entry.platform));
    ImGui::SetItemTooltip("%s", entry.path.c_str());
    ImGui::EndChild();
}

void GameSession::DrawDataPanel(float width, float height)
{
    ImGui::BeginChild("Data packages", ImVec2(width, height), ImGuiChildFlags_Borders);
    ImGui::TextUnformatted("Data packages");
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh"))
        RefreshDataFiles();
    ImGui::Separator();
    if (dataFiles.empty())
        ImGui::TextDisabled("No package files in Data");
    ImGui::BeginDisabled(!workspace.IsReady());
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(dataFiles.size()));
    while (clipper.Step())
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
        {
            const auto& path = dataFiles[static_cast<size_t>(i)];
            const auto label = FileName(path);
            ImGui::PushID(i);
            if (ImGui::Selectable(label.c_str(), workspace.IsPackageOpen(path)))
                workspace.Open(path);
            ImGui::SetItemTooltip("%s", path.c_str());
            ImGui::PopID();
        }
    ImGui::EndDisabled();
    ImGui::EndChild();
}
