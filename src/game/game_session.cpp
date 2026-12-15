#include "game/game_session.h"
#include "app/app_menu.h"
#include "ui/widgets.h"
#include "imgui.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>

namespace
{
    bool IsPackageExtension(const std::filesystem::path& path)
    {
        const auto ext = path.extension().string();
        return ext == ".pkz" || ext == ".pak" || ext == ".PKZ" || ext == ".PAK";
    }

    std::string FileLabel(const std::string& path)
    {
        return std::filesystem::u8path(path).filename().u8string();
    }
}

GameSession::GameSession(GLFWwindow* window, GameEntry entry)
    : window(window), entry(std::move(entry)), workspace(std::make_unique<Workspace>(window))
{
    RefreshDataFiles();
    EnsureMainLoaded();
}

void GameSession::EnsureMainLoaded()
{
    if (mainLoadStarted)
        return;
    const auto mainPath = std::filesystem::u8path(entry.path) / "Data" / "Main.pkz";
    if (std::filesystem::exists(mainPath))
    {
        const std::string path = mainPath.u8string();
        mainPackage.BeginLoad(path);
        workspace->Open(path);
        mainLoadStarted = true;
    }
}

void GameSession::RefreshDataFiles()
{
    dataFiles.clear();
    const auto dataDir = std::filesystem::u8path(entry.path) / "Data";
    std::error_code error;
    if (!std::filesystem::is_directory(dataDir, error))
        return;
    for (const auto& item : std::filesystem::directory_iterator(dataDir, error))
    {
        if (!item.is_regular_file(error))
            continue;
        if (!IsPackageExtension(item.path()))
            continue;
        dataFiles.push_back(item.path().u8string());
    }
    std::sort(dataFiles.begin(), dataFiles.end(), [](const std::string& a, const std::string& b) {
        return FileLabel(a) < FileLabel(b);
    });
}

void GameSession::OpenPackagePath(const std::string& path)
{
    if (path.empty() || !workspace)
        return;
    workspace->Open(path);
}

void GameSession::Execute(Command command)
{
    if (workspace)
        workspace->Execute(command);
}

void GameSession::UpdateMenus(AppMenu& menu) const
{
    if (workspace)
        workspace->UpdateMenus(menu);
}

void GameSession::Draw()
{
    mainPackage.PollLoad();

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("GameSession", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    DrawHeader();

    const float bodyHeight = std::max(1.0f, ImGui::GetContentRegionAvail().y);
    const float width = ImGui::GetContentRegionAvail().x;
    dataPanelWidth = std::clamp(dataPanelWidth, 160.0f, std::max(160.0f, width * 0.4f));

    const float mainWidth = std::max(1.0f, width - dataPanelWidth - 4.0f);
    DrawWorkspaceArea(mainWidth, bodyHeight);
    ImGui::SameLine(0, 0);
    Splitter("Data splitter", ImVec2(4.0f, bodyHeight), SplitAxis::Horizontal, dataPanelWidth, -1.0f);
    ImGui::SameLine(0, 0);
    DrawDataPanel(dataPanelWidth, bodyHeight);

    ImGui::End();
    ImGui::PopStyleVar();
}

void GameSession::DrawHeader()
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 8));
    ImGui::BeginChild("GameHeader", ImVec2(0, ImGui::GetFrameHeight() * 2.2f), ImGuiChildFlags_Borders);
    if (ImGui::Button("Back"))
        wantsClose = true;
    ImGui::SameLine();
    ImGui::Text("%s  [%s]", entry.title.c_str(), PlatformLabel(entry.platform));
    ImGui::SameLine();
    ImGui::TextDisabled("%s", entry.path.c_str());
    if (mainPackage.IsLoading())
    {
        ImGui::SameLine();
        ImGui::TextDisabled("Loading Main.pkz...");
    }
    else if (mainPackage.package)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("Main.pkz ready");
    }
    else if (!mainPackage.error.empty())
    {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "Main.pkz: %s", mainPackage.error.c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void GameSession::DrawWorkspaceArea(float width, float height)
{
    ImGui::BeginChild("WorkspaceArea", ImVec2(width, height), ImGuiChildFlags_None);
    if (workspace)
        workspace->DrawEmbedded();
    ImGui::EndChild();
}

void GameSession::DrawDataPanel(float width, float height)
{
    ImGui::BeginChild("DataPanel", ImVec2(width, height), ImGuiChildFlags_Borders);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 8));
    ImGui::BeginChild("DataInner", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);

    ImGui::TextUnformatted("Data packages");
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh"))
        RefreshDataFiles();
    ImGui::Separator();

    if (dataFiles.empty())
        ImGui::TextDisabled("No .pkz / .pak files found in /Data");

    for (const auto& path : dataFiles)
    {
        const std::string name = FileLabel(path);
        const bool isMain = name == "Main.pkz" || name == "Main.pak";
        if (ImGui::Selectable(name.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick))
        {
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked())
                OpenPackagePath(path);
        }
        if (isMain)
            ImGui::SetItemTooltip("Main package (also kept loaded in background)");
        else
            ImGui::SetItemTooltip("%s", path.c_str());
    }

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::EndChild();
}
