#include "game/game_config.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace
{
    std::filesystem::path ConfigPath()
    {
#ifdef _WIN32
        const char* appData = std::getenv("APPDATA");
        if (!appData)
            return {};
        return std::filesystem::u8path(appData) / "pkzgui" / "games.txt";
#else
        const char* home = std::getenv("HOME");
        if (!home)
            return {};
#ifdef __APPLE__
        return std::filesystem::u8path(home) / "Library" / "Application Support" / "pkzgui" / "games.txt";
#else
        const char* config = std::getenv("XDG_CONFIG_HOME");
        const auto root = config ? std::filesystem::u8path(config) : std::filesystem::u8path(home) / ".config";
        return root / "pkzgui" / "games.txt";
#endif
#endif
    }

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

const GameDefinition* GameDefinitions(size_t& count)
{
    static const GameDefinition kDefs[] = {
        {"Spider-Man: Edge of Time", GamePlatform::ReEOT, "X360 / Re-EOT"},
        {"Spider-Man: Shattered Dimensions", GamePlatform::X360, "X360"},
        {"Spider-Man: Shattered Dimensions", GamePlatform::PC, "PC"},
    };
    count = sizeof(kDefs) / sizeof(kDefs[0]);
    return kDefs;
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
    const auto file = ConfigPath();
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
    const auto file = ConfigPath();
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
