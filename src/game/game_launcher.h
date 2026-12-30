#pragma once
#include "game/game_config.h"
#include <optional>
#include <string>

struct GLFWwindow;

class GameLauncher
{
public:
    explicit GameLauncher(GLFWwindow* window);

    void Load();
    void Draw();
    std::optional<GameEntry> TakeOpenRequest();
    bool TakeSoloRequest();

private:
    void DrawAddPanel();
    void DrawEntryList();

    GLFWwindow* window = nullptr;
    GameConfig config;
    size_t selectedDefinition = 0;
    int selectedEntry = -1;
    char pathBuffer[1024] = {};
    std::optional<GameEntry> openRequest;
    bool soloRequest = false;
};
