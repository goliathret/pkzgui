#pragma once
#include "game/game_config.h"
#include "package/package_session.h"
#include "ui/workspace.h"
#include <memory>
#include <string>
#include <vector>

struct GLFWwindow;
class AppMenu;

class GameSession
{
public:
    GameSession(GLFWwindow* window, GameEntry entry);
    GameSession(const GameSession&) = delete;
    GameSession& operator=(const GameSession&) = delete;

    const GameEntry& Entry() const { return entry; }
    PackageSession& MainPackage() { return mainPackage; }
    const PackageSession& MainPackage() const { return mainPackage; }

    void Draw();
    void Execute(Command command);
    void UpdateMenus(AppMenu& menu) const;
    bool WantsClose() const { return wantsClose; }
    void ClearCloseRequest() { wantsClose = false; }

    void OpenPackagePath(const std::string& path);

private:
    void RefreshDataFiles();
    void EnsureMainLoaded();
    void DrawHeader();
    void DrawDataPanel(float width, float height);
    void DrawWorkspaceArea(float width, float height);

    GLFWwindow* window = nullptr;
    GameEntry entry;
    PackageSession mainPackage;
    std::unique_ptr<Workspace> workspace;
    std::vector<std::string> dataFiles;
    bool wantsClose = false;
    bool mainLoadStarted = false;
    float dataPanelWidth = 260.0f;
};
