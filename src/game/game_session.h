#pragma once
#include "game/game_config.h"
#include "ui/workspace.h"

class GameSession
{
public:
    GameSession(GLFWwindow* window, GameEntry entry);

    void Draw();
    void Execute(Command command) { workspace.Execute(command); }
    void UpdateMenus(AppMenu& menu) const { workspace.UpdateMenus(menu); }
    bool WantsClose() const { return wantsClose; }
    void Open(const std::string& path) { workspace.Open(path); }

private:
    void RefreshDataFiles();
    void DrawHeader();
    void DrawDataPanel(float width, float height);

    GameEntry entry;
    Workspace workspace;
    std::filesystem::path dataDirectory;
    std::filesystem::path mainPath;
    std::filesystem::path streamsPath;
    std::vector<std::string> dataFiles;
    bool wantsClose = false;
    float dataPanelWidth = 260.0f;
};
