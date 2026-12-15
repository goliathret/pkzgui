#include "game/game_launcher.h"
#include "platform/platform.h"
#include "imgui.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <utility>

GameLauncher::GameLauncher(GLFWwindow* window) : window(window)
{
}

void GameLauncher::Load()
{
    config.Load();
}

std::optional<GameEntry> GameLauncher::TakeOpenRequest()
{
    return std::exchange(openRequest, std::nullopt);
}

bool GameLauncher::TakeSoloRequest()
{
    return std::exchange(soloRequest, false);
}

void GameLauncher::Draw()
{
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::Begin("Game Launcher", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    const float margin = 24.0f;
    const float available = ImGui::GetContentRegionAvail().x - margin * 2;
    const float leftWidth = available * 0.42f;
    const float rightWidth = available - leftWidth - 16.0f;

    ImGui::SetCursorPosX(margin);
    if (ImGui::Button("Solo pack mode"))
        soloRequest = true;
    ImGui::SetCursorPosX(margin);
    ImGui::BeginChild("AddGame", ImVec2(leftWidth, 0), ImGuiChildFlags_Borders);
    DrawAddPanel();
    ImGui::EndChild();

    ImGui::SameLine(0, 16);
    ImGui::BeginChild("GameList", ImVec2(rightWidth, 0), ImGuiChildFlags_Borders);
    DrawEntryList();
    ImGui::EndChild();

    ImGui::End();
}

void GameLauncher::DrawAddPanel()
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 12));
    ImGui::BeginChild("AddInner", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);

    ImGui::TextUnformatted("Add game");
    ImGui::Spacing();

    size_t defCount = 0;
    const GameDefinition* defs = GameDefinitions(defCount);
    if (selectedDefinition < 0 || static_cast<size_t>(selectedDefinition) >= defCount)
        selectedDefinition = 0;

    if (ImGui::BeginCombo("##GameDef", defs[selectedDefinition].title))
    {
        for (size_t i = 0; i < defCount; ++i)
        {
            char label[256];
            std::snprintf(label, sizeof(label), "%s  [%s]", defs[i].title, defs[i].platformLabel);
            if (ImGui::Selectable(label, static_cast<int>(i) == selectedDefinition))
                selectedDefinition = static_cast<int>(i);
        }
        ImGui::EndCombo();
    }

    ImGui::TextDisabled("Platform: %s", defs[selectedDefinition].platformLabel);
    ImGui::Spacing();
    ImGui::TextUnformatted("Game path");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##Path", pathBuffer, sizeof(pathBuffer));
    if (ImGui::Button("Browse..."))
    {
        const std::string folder = PickFolder(window);
        if (!folder.empty())
        {
            std::strncpy(pathBuffer, folder.c_str(), sizeof(pathBuffer) - 1);
            pathBuffer[sizeof(pathBuffer) - 1] = 0;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Add"))
    {
        if (pathBuffer[0])
        {
            GameEntry entry;
            entry.title = defs[selectedDefinition].title;
            entry.platform = defs[selectedDefinition].platform;
            entry.path = pathBuffer;
            config.Add(std::move(entry));
            pathBuffer[0] = 0;
        }
    }

    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void GameLauncher::DrawEntryList()
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 12));
    ImGui::BeginChild("ListInner", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);

    ImGui::TextUnformatted("Saved games");
    ImGui::Spacing();

    if (config.Empty())
    {
        ImGui::TextDisabled("No games added yet.");
        ImGui::EndChild();
        ImGui::PopStyleVar();
        return;
    }

    const auto& entries = config.Entries();
    for (size_t i = 0; i < entries.size(); ++i)
    {
        const auto& entry = entries[i];
        ImGui::PushID(static_cast<int>(i));
        const bool selected = selectedEntry == static_cast<int>(i);
        char label[512];
        std::snprintf(label, sizeof(label), "%s  [%s]\n%s", entry.title.c_str(), PlatformLabel(entry.platform),
            entry.path.c_str());
        if (ImGui::Selectable(label, selected, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, ImGui::GetTextLineHeight() * 2.4f)))
        {
            selectedEntry = static_cast<int>(i);
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                openRequest = entry;
        }
        ImGui::PopID();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    const bool hasSelection = selectedEntry >= 0 && static_cast<size_t>(selectedEntry) < entries.size();
    ImGui::BeginDisabled(!hasSelection);
    if (ImGui::Button("Open", ImVec2(120, 0)) && hasSelection)
        openRequest = entries[static_cast<size_t>(selectedEntry)];
    ImGui::SameLine();
    if (ImGui::Button("Change path", ImVec2(120, 0)) && hasSelection)
    {
        const std::string folder = PickFolder(window);
        if (!folder.empty())
            config.SetPath(static_cast<size_t>(selectedEntry), folder);
    }
    ImGui::SameLine();
    if (ImGui::Button("Remove", ImVec2(120, 0)) && hasSelection)
    {
        config.Remove(static_cast<size_t>(selectedEntry));
        selectedEntry = -1;
    }
    ImGui::EndDisabled();

    ImGui::EndChild();
    ImGui::PopStyleVar();
}
