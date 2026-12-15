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

    std::string TabLabel(const std::string& path)
    {
        return std::filesystem::u8path(path).filename().u8string();
    }
}

GameSession::GameSession(GLFWwindow* window, GameEntry entry) : window(window), entry(std::move(entry))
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
        mainPackage.BeginLoad(mainPath.u8string());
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
        return TabLabel(a) < TabLabel(b);
    });
}

void GameSession::Poll()
{
    mainPackage.PollLoad();
}

int GameSession::FindTab(const std::string& path) const
{
    for (size_t i = 0; i < tabs.size(); ++i)
        if (tabs[i].path == path)
            return static_cast<int>(i);
    return -1;
}

void GameSession::OpenPackagePath(const std::string& path)
{
    if (path.empty())
        return;
    const int existing = FindTab(path);
    if (existing >= 0)
    {
        activeTab = existing;
        return;
    }
    PackageTab tab;
    tab.path = path;
    tab.label = TabLabel(path);
    tab.workspace = std::make_unique<Workspace>(window);
    tab.workspace->Open(path);
    tabs.push_back(std::move(tab));
    activeTab = static_cast<int>(tabs.size()) - 1;
}

void GameSession::Execute(Command command)
{
    if (command == Command::OpenPackage)
    {
        RefreshDataFiles();
        return;
    }
    if (activeTab >= 0 && activeTab < static_cast<int>(tabs.size()) && tabs[static_cast<size_t>(activeTab)].workspace)
        tabs[static_cast<size_t>(activeTab)].workspace->Execute(command);
}

void GameSession::UpdateMenus(AppMenu& menu) const
{
    if (activeTab >= 0 && activeTab < static_cast<int>(tabs.size()) && tabs[static_cast<size_t>(activeTab)].workspace)
        tabs[static_cast<size_t>(activeTab)].workspace->UpdateMenus(menu);
    else
    {
        menu.SetEnabled(Command::OpenPackage, true);
        menu.SetEnabled(Command::MergePackage, false);
        menu.SetEnabled(Command::Save, false);
        menu.SetEnabled(Command::SaveAs, false);
        menu.SetEnabled(Command::ExtractAll, false);
        menu.SetEnabled(Command::FindPackage, false);
        for (Command command : {Command::ExtractTexture, Command::ReplaceTexture, Command::ExtractTextureBmp,
                 Command::ReplaceTextureBmp, Command::ExtractTextureDds, Command::ReplaceTextureDds,
                 Command::ExtractAudio, Command::PlayAudio})
            menu.SetEnabled(command, false);
    }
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
    else if (!mainPackage.error.empty())
    {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "Main.pkz: %s", mainPackage.error.c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void GameSession::DrawPackageTabs()
{
    if (tabs.empty())
        return;
    if (ImGui::BeginTabBar("PackageTabs", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_AutoSelectNewTabs))
    {
        int closeIndex = -1;
        for (int i = 0; i < static_cast<int>(tabs.size()); ++i)
        {
            bool open = true;
            if (ImGui::BeginTabItem(tabs[static_cast<size_t>(i)].label.c_str(), &open))
            {
                activeTab = i;
                ImGui::EndTabItem();
            }
            if (!open)
                closeIndex = i;
        }
        ImGui::EndTabBar();
        if (closeIndex >= 0)
        {
            tabs.erase(tabs.begin() + closeIndex);
            if (activeTab >= static_cast<int>(tabs.size()))
                activeTab = static_cast<int>(tabs.size()) - 1;
            if (activeTab < 0 && !tabs.empty())
                activeTab = 0;
        }
    }
}

void GameSession::DrawWorkspaceArea(float width, float height)
{
    ImGui::BeginChild("WorkspaceArea", ImVec2(width, height), ImGuiChildFlags_None);
    DrawPackageTabs();
    const float remaining = ImGui::GetContentRegionAvail().y;
    if (activeTab >= 0 && activeTab < static_cast<int>(tabs.size()) && tabs[static_cast<size_t>(activeTab)].workspace)
    {
        ImGui::BeginChild("ActiveWorkspace", ImVec2(0, remaining), ImGuiChildFlags_None);
        tabs[static_cast<size_t>(activeTab)].workspace->DrawEmbedded();
        ImGui::EndChild();
    }
    else
    {
        ImGui::BeginChild("EmptyWorkspace", ImVec2(0, remaining), ImGuiChildFlags_Borders);
        ImGui::EndChild();
    }
    ImGui::EndChild();
}

void GameSession::DrawDataPanel(float width, float height)
{
    ImGui::BeginChild("DataPanel", ImVec2(width, height), ImGuiChildFlags_Borders);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 8));
    ImGui::BeginChild("DataInner", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiChildFlags_AlwaysUseWindowPadding);

    ImGui::TextUnformatted("Data packages");
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh"))
        RefreshDataFiles();
    ImGui::Separator();

    if (dataFiles.empty())
        ImGui::TextDisabled("No .pkz / .pak files found in /Data");

    for (const auto& path : dataFiles)
    {
        const std::string name = TabLabel(path);
        const bool isMain = name == "Main.pkz" || name == "Main.pak";
        const int tabIndex = FindTab(path);
        const bool open = tabIndex >= 0;
        if (open)
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
        if (ImGui::Selectable(name.c_str(), open, ImGuiSelectableFlags_AllowDoubleClick))
        {
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked())
                OpenPackagePath(path);
        }
        if (open)
            ImGui::PopStyleColor();
        if (isMain)
            ImGui::SetItemTooltip("Main package (also kept loaded in background)");
        else
            ImGui::SetItemTooltip("%s", path.c_str());
    }

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::EndChild();
}
