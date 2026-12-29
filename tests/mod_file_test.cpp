#include "mod/mod_file.h"
#include "package/bulk_export.h"
#include "package/package_search.h"
#include "platform/platform.h"
#include "tests/mod_pack_fixture.h"
#include "Resource/ResourceHeader.h"
#include <iostream>
#include <thread>

namespace
{
    using Kind = ModFileContents::Kind;

    void Check(bool ok, const char* message)
    {
        if (!ok)
            throw std::runtime_error(message);
    }

    std::vector<uint8_t> Wasm()
    {
        return {0,    'a', 's', 'm', 1,   0,   0,   0,   2,   11,  1,   5,   'r', 'e', 'e', 'o', 't', 1,
                'x',  0,   0,   3,   2,   1,   0,   7,   7,   1,   3,   'r', 'u', 'n', 0,   1};
    }

    std::vector<uint8_t> InnerPackage()
    {
        PKPackage package;
        auto resource = CMChunk::Container(GenSub_Resource, 1);
        resource.AddChild(CMChunkResourceHeader::Build(7, kCMResourceType_HAnim, 31, 0, 0, 0, "WebHang_In"));
        auto library = CMChunk::Container(Gen_HAnimLibrary, 1);
        library.AddChild(std::move(resource));
        auto root = CMChunk::Container(Root, 1);
        root.AddChild(std::move(library));
        package.rootChunks.push_back(std::move(root));
        return BUCompress::Compress(package.Serialize());
    }

    ModPackFixture::Files Files()
    {
        const std::vector<uint8_t> pixels(4 * 2 * 4, 200);
        return {{"logic.wasm", Wasm()},
                {"cards/one.png", BUPng::EncodeRGBA8(pixels.data(), 4, 2)},
                {"shaders/ink.hlsl", ModPackFixture::Bytes("float4 main() : SV_Target\n{\n}\n")},
                {"animations/hang.pkz", InnerPackage()},
                {"data/table.bin", {0, 1, 2, 255}},
                {"../outside.txt", ModPackFixture::Bytes("no")}};
    }

    void PreviewTests(const PackageSession& session)
    {
        const auto& files = session.mod->Files();
        const Kind kinds[] = {Kind::WebAssembly, Kind::Image, Kind::Text, Kind::Package, Kind::Binary, Kind::Text};
        for (size_t i = 0; i < files.size(); ++i)
            Check(LoadModFile(files[i]).kind == kinds[i], "A file was taken for another kind");
        const auto wasm = LoadModFile(files[0]).text;
        Check(wasm.find("reeot.x  (function)") != std::string::npos && wasm.find("run  (function)") != std::string::npos,
            "The WebAssembly summary misses imports or exports");
        const auto image = LoadModFile(files[1]).image;
        Check(image.width == 4 && image.height == 2, "The image was not decoded");
        Check(LoadModFile(files[3]).text.find("WebHang_In") != std::string::npos, "The inner package was not listed");
        Check(LoadModFile(files[4]).text.find("00 01 02 FF") != std::string::npos, "Binary data was not shown");
        Check(ListModFiles(*session.mod).find("cards/one.png  (Image, ") != std::string::npos, "The file list is wrong");
    }

    void SearchTests(const PackageSession& session)
    {
        PackageSearch search;
        search.Build(session.package.get(), session.Mod());
        search.Filter("cards png");
        Check(search.Count() == 1 && search.Result(0).chunk == session.mod->Files()[1].chunk &&
                search.Result(0).label == "cards/one.png",
            "Files can not be found by their path");
    }

    void InnerPackageTests(PackageSession& session)
    {
        const auto& file = session.mod->Files()[3];
        const std::string outer = session.path;
        Check(session.BeginLoad(file.chunk->data, {"", "hang.pkz", outer}), "The inner package did not start loading");
        while (session.IsLoading())
        {
            session.PollLoad();
            std::this_thread::yield();
        }
        Check(session.error.empty() && !session.mod && session.path.empty() && session.name == "hang.pkz" &&
                session.parent == outer,
            "The inner package did not open, or could be saved over the mod");
        Check(session.Load(session.parent) && session.mod && session.parent.empty() && session.path == outer,
            "The way back to the mod is lost");
    }

    void ExtractTests(const PackageSession& session, const std::filesystem::path& folder)
    {
        const auto counts = CountExportable(*session.package, session.Mod());
        Check(counts.files == 5 && !counts.textures, "The files to extract were counted wrong");
        BulkExport bulk;
        Check(bulk.Start(*session.package, session.Mod(), folder, {}) == 5, "The wrong files were queued");
        std::optional<BulkExport::Result> result;
        while (!(result = bulk.Poll()))
            std::this_thread::yield();
        Check(result->written == 5 && result->failures.empty(), "Extraction failed");
        for (size_t i = 0; i < 5; ++i)
            Check(ReadFile(folder / std::filesystem::u8path(session.mod->Files()[i].path)) == session.mod->Files()[i].chunk->data,
                "An extracted file differs");
        Check(!std::filesystem::exists(folder.parent_path() / "outside.txt"), "A file left the chosen folder");
    }

    void ManifestTests(const std::filesystem::path& directory)
    {
        Check(ReadModManifest(directory / "mod.pkz").empty() && ReadModManifest({}).empty(), "A missing manifest was found");
        WriteFile(directory / "mod.toml", ModPackFixture::Bytes("[mod]\nid = \"test\"\n"));
        Check(ReadModManifest(directory / "mod.pkz").find("id = \"test\"") != std::string::npos, "The manifest was not read");
        std::filesystem::remove(directory / "mod.toml");
    }
}

int main(int argc, char** argv)
{
    try
    {
        Check(argc == 2, "Expected fixture directory");
        const auto directory = std::filesystem::u8path(argv[1]);
        std::filesystem::create_directories(directory);
        const auto path = directory / "mod.pkz";
        const auto bytes = ModPackFixture::Build(Files()).Serialize();
        WriteFile(path, BUCompress::Compress(bytes));

        PackageSession session;
        Check(session.Load(path.u8string()) && session.mod && session.mod->Files().size() == Files().size(),
            "The mod was not recognized");
        PreviewTests(session);
        SearchTests(session);
        ExtractTests(session, directory / "extracted");
        ManifestTests(directory);
        InnerPackageTests(session);
        Check(session.Save(path.u8string()) && session.Load(path.u8string()) && session.package->Serialize() == bytes,
            "Saving changed the mod");
        std::cout << "Mod files, previews, search, extraction and inner packages passed\n";
        return 0;
    }
    catch (const std::exception& ex)
    {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
