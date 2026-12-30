#include "mod/mod_file.h"
#include "mod/wasm_summary.h"
#include "platform/platform.h"
#include "texture/texture.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>

namespace
{
    using Kind = ModFileContents::Kind;

    constexpr const char* kManifestName = "mod.toml";

    bool StartsWith(const std::vector<uint8_t>& bytes, std::initializer_list<uint8_t> signature)
    {
        return bytes.size() >= signature.size() && std::equal(signature.begin(), signature.end(), bytes.begin());
    }

    std::string Extension(const std::string& path)
    {
        const size_t dot = path.find_last_of("./");
        std::string extension = dot == std::string::npos || path[dot] == '/' ? "" : path.substr(dot + 1);
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return std::tolower(c); });
        return extension;
    }

    bool IsText(const std::vector<uint8_t>& bytes)
    {
        const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return PKModPack::IsUtf8(text) && std::none_of(text.begin(), text.end(), [](char c) {
            return uint8_t(c) < 32 && c != '\n' && c != '\r' && c != '\t';
        });
    }

    std::string HexDump(const std::vector<uint8_t>& bytes)
    {
        constexpr size_t kShown = 4096, kRow = 16;
        const size_t shown = std::min(bytes.size(), kShown);
        std::string dump;
        char field[16];
        for (size_t row = 0; row < shown; row += kRow)
        {
            std::snprintf(field, sizeof(field), "%08zX  ", row);
            dump += field;
            std::string letters;
            for (size_t i = row; i < row + kRow; ++i)
            {
                if (i < shown)
                    std::snprintf(field, sizeof(field), "%02X ", bytes[i]);
                dump += i < shown ? field : "   ";
                if (i < shown)
                    letters += bytes[i] >= 32 && bytes[i] < 127 ? char(bytes[i]) : '.';
            }
            dump += " " + letters + "\n";
        }
        if (shown < bytes.size())
            dump += "... " + std::to_string(bytes.size() - shown) + " more bytes\n";
        return dump;
    }

    std::string SummarizePackage(const std::vector<uint8_t>& bytes)
    {
        PKPackage package;
        package.ReadFromMemoryAutoEndian(bytes);
        std::map<std::string, std::string> resources;
        package.ForEachChunk([&](const CMChunk& chunk) {
            const auto* header =
                chunk.GetMaskedID() == GenSub_Resource ? chunk.FindChild(GenSub_ResourceHeader) : nullptr;
            if (!header)
                return;
            const CMChunkResourceHeader resource(*header);
            resources[resource.GetResourceTypeName()] += "  " + resource.GetName() + "\n";
        });
        std::string summary;
        for (const auto& [type, names] : resources)
            summary += type + " (" + std::to_string(std::count(names.begin(), names.end(), '\n')) + ")\n" + names + "\n";
        return summary.empty() ? "This package has no resources." : summary;
    }
}

const char* ModFileKindName(Kind kind)
{
    switch (kind)
    {
    case Kind::Text:
        return "Text";
    case Kind::Image:
        return "Image";
    case Kind::WebAssembly:
        return "WebAssembly logic";
    case Kind::Package:
        return "Game package";
    default:
        return "Binary data";
    }
}

Kind DetectModFileKind(const PKModPack::File& file)
{
    if (!file.chunk)
        return Kind::Binary;
    const auto& bytes = file.chunk->data;
    const std::string extension = Extension(file.path);
    if (StartsWith(bytes, {0x89, 'P', 'N', 'G'}) || StartsWith(bytes, {'D', 'D', 'S', ' '}) ||
        StartsWith(bytes, {0xFF, 0xD8, 0xFF}) || (extension == "bmp" && StartsWith(bytes, {'B', 'M'})))
        return Kind::Image;
    if (StartsWith(bytes, {0, 'a', 's', 'm'}))
        return Kind::WebAssembly;
    if (BUDecompress::IsCompressed(bytes.data(), bytes.size()) || extension == "pkz" || extension == "pak")
        return Kind::Package;
    return IsText(bytes) ? Kind::Text : Kind::Binary;
}

ModFileContents LoadModFile(const PKModPack::File& file)
{
    if (!file.chunk)
        throw std::runtime_error("The pack does not hold " + file.path + ".");
    const auto& bytes = file.chunk->data;
    ModFileContents contents;
    contents.kind = DetectModFileKind(file);
    switch (contents.kind)
    {
    case Kind::Text:
        contents.text.assign(bytes.begin(), bytes.end());
        break;
    case Kind::Image:
        contents.image = DecodeTextureImage(bytes);
        break;
    case Kind::WebAssembly:
        contents.text = SummarizeWasm(bytes);
        break;
    case Kind::Package:
        contents.text = SummarizePackage(bytes);
        break;
    default:
        contents.text = HexDump(bytes);
        break;
    }
    return contents;
}

std::string ListModFiles(const PKModPack& pack)
{
    std::string list;
    for (const auto& file : pack.Files())
    {
        list += file.path + "  (";
        list += file.chunk ? std::string(ModFileKindName(DetectModFileKind(file))) + ", " +
                                 std::to_string(file.chunk->data.size()) + " bytes"
                           : "missing";
        list += file.chunk && !file.intact ? ", damaged)\n" : ")\n";
    }
    return list;
}

std::string ReadModManifest(const std::filesystem::path& package)
{
    const auto path = package.parent_path() / kManifestName;
    std::error_code error;
    if (package.empty() || !std::filesystem::is_regular_file(path, error))
        return {};
    const auto bytes = ReadFile(path);
    return IsText(bytes) ? std::string(bytes.begin(), bytes.end()) : std::string();
}

void ExtractModFile(const PKModPack::File& file, const std::filesystem::path& destination)
{
    if (!file.chunk)
        throw std::runtime_error("The pack does not hold " + file.path + ".");
    WriteFile(destination, file.chunk->data);
}
