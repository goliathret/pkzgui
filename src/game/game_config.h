#pragma once
#include <string>
#include <vector>

enum class GamePlatform
{
    X360,
    PC,
    ReEOT
};

struct GameDefinition
{
    const char* title;
    GamePlatform platform;
    const char* platformLabel;
};

struct GameEntry
{
    std::string title;
    GamePlatform platform = GamePlatform::X360;
    std::string path;
    std::string id;
};

const GameDefinition* GameDefinitions(size_t& count);
const char* PlatformLabel(GamePlatform platform);
std::string MakeGameEntryId(const std::string& title, GamePlatform platform, const std::string& path);

class GameConfig
{
public:
    void Load();
    void Save() const;

    const std::vector<GameEntry>& Entries() const { return entries; }
    void Add(GameEntry entry);
    void Remove(size_t index);
    void SetPath(size_t index, std::string path);
    bool Empty() const { return entries.empty(); }

private:
    std::vector<GameEntry> entries;
};
