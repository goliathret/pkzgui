#include "game/game_config.h"
#include "platform/platform.h"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace
{
    std::string PlatformToString(GamePlatform platform)
    {
        switch (platform)
        {
        case GamePlatform::X360: return "X360";
        case GamePlatform::PC: return "PC";
        case GamePlatform::ReEOT: return "Re-EOT";
        }
        return "X360";
    }

    GamePlatform PlatformFromString(const std::string& value)
    {
        if (value == "PC")
            return GamePlatform::PC;
        if (value == "Re-EOT")
            return GamePlatform::ReEOT;
        return GamePlatform::X360;
    }
}

const std::vector<GameDefinition>& GameDefinitions()
{
    static const std::vector<GameDefinition> definitions = {
        {"Spider-Man: Edge of Time", GamePlatform::ReEOT},
        {"Spider-Man: Shattered Dimensions", GamePlatform::X360},
        {"Spider-Man: Shattered Dimensions", GamePlatform::PC},
        {"The Amazing Spider-Man", GamePlatform::PC},
        {"The Amazing Spider-Man", GamePlatform::X360},
        {"The Amazing Spider-Man 2", GamePlatform::PC},
        {"The Amazing Spider-Man 2", GamePlatform::X360},
    };
    return definitions;
}

const char* PlatformLabel(GamePlatform platform)
{
    switch (platform)
    {
    case GamePlatform::X360: return "X360";
    case GamePlatform::PC: return "PC";
    case GamePlatform::ReEOT: return "X360 / Re-EOT";
    }
    return "X360";
}

std::string MakeGameEntryId(const std::string& title, GamePlatform platform, const std::string& path)
{
    return title + "|" + PlatformToString(platform) + "|" + path;
}

void GameConfig::Load()
{
    entries.clear();
    const auto file = ConfigFile("games.txt");
    if (file.empty())
        return;
    std::ifstream input(file);
    if (!input)
        return;
    std::string line;
    while (std::getline(input, line))
    {
        if (line.empty())
            continue;
        std::istringstream stream(line);
        std::string platformStr;
        std::string title;
        std::string path;
        if (!std::getline(stream, platformStr, '\t'))
            continue;
        if (!std::getline(stream, title, '\t'))
            continue;
        if (!std::getline(stream, path))
            continue;
        GameEntry entry;
        entry.platform = PlatformFromString(platformStr);
        entry.title = title;
        entry.path = path;
        entry.id = MakeGameEntryId(entry.title, entry.platform, entry.path);
        entries.push_back(std::move(entry));
    }
}

void GameConfig::Save() const
{
    const auto file = ConfigFile("games.txt");
    if (file.empty())
        return;
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    std::ofstream output(file);
    if (!output)
        return;
    for (const auto& entry : entries)
        output << PlatformToString(entry.platform) << '\t' << entry.title << '\t' << entry.path << '\n';
}

void GameConfig::Add(GameEntry entry)
{
    entry.id = MakeGameEntryId(entry.title, entry.platform, entry.path);
    for (const auto& existing : entries)
        if (existing.id == entry.id)
            return;
    entries.push_back(std::move(entry));
    Save();
}

void GameConfig::Remove(size_t index)
{
    if (index >= entries.size())
        return;
    entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(index));
    Save();
}

void GameConfig::SetPath(size_t index, std::string path)
{
    if (index >= entries.size())
        return;
    entries[index].path = std::move(path);
    entries[index].id = MakeGameEntryId(entries[index].title, entries[index].platform, entries[index].path);
    Save();
}
