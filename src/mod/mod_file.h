#pragma once
#include "BaseUtils/BUPng.h"
#include "Package/PKModPack.h"
#include <filesystem>
#include <string>

struct ModFileContents
{
    enum class Kind
    {
        Text,
        Image,
        WebAssembly,
        Package,
        Binary,
    };

    Kind kind = Kind::Binary;
    std::string text;
    BUPng::Image image;
};

const char* ModFileKindName(ModFileContents::Kind kind);
ModFileContents::Kind DetectModFileKind(const PKModPack::File& file);
ModFileContents LoadModFile(const PKModPack::File& file);
std::string ListModFiles(const PKModPack& pack);
std::string ReadModManifest(const std::filesystem::path& package);
void ExtractModFile(const PKModPack::File& file, const std::filesystem::path& destination);
