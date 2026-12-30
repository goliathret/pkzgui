#include "package/package_session.h"
#include "package/package_layout.h"
#include "package/package_catalog.h"
#include "platform/platform.h"
#include "Package/PKPackageBuilder.h"
#include "package/string_table.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

namespace
{
    void Check(bool condition, const char* message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    void FinishLoad(PackageSession& session)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (session.IsLoading())
        {
            if (std::chrono::steady_clock::now() > deadline)
                throw std::runtime_error("Background loading timed out");
            session.PollLoad();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    void ByteOrderAndCompressionTests(PackageSession& session, const std::filesystem::path& directory)
    {
        for (bool littleEndian : {false, true})
        {
            PKPackage fixture;
            fixture.isLittleEndian = littleEndian;
            CMChunk root = CMChunk::Container(CMChunkTypes::Root, 1);
            root.AddChild(CMChunk::Leaf(CMChunkTypes::Gen_LevelHeader, 3, {1, 2, 3, 4}));
            fixture.rootChunks.push_back(std::move(root));
            for (bool compressed : {false, true})
            {
                const auto path = directory / std::filesystem::u8path("package-\xC3\xA9.pkz");
                auto bytes = fixture.Serialize();
                if (compressed)
                    bytes = BUCompress::Compress(bytes);
                WriteFile(path, bytes);
                Check(session.Load(path.u8string()), "Fixture should load");
                Check(session.error.empty(), "Successful load should clear errors");
                Check(session.package->isLittleEndian == littleEndian, "Wrong byte order");
                Check(session.package->wasCompressed == compressed, "Wrong compression state");
                Check(session.selected == &session.package->rootChunks.front(), "Initial selection missing");
                Check(session.selected->children.front().data == std::vector<uint8_t>({1, 2, 3, 4}), "Payload changed");
            }
        }
    }

    void Tasm2Xbox360SaveTest(PackageSession& session, const std::filesystem::path& directory)
    {
        PKPackage fixture;
        auto root = CMChunk::Container(Root, 1, true);
        root.AddChild(CMChunk::Leaf(Gen_LevelHeader, 3, std::vector<uint8_t>(0x48000, 0x12), true));
        fixture.rootChunks.push_back(std::move(root));
        BUCompress::Options options;
        options.wideBigEndian = true;
        const auto expected = fixture.Serialize();
        const auto input = directory / "tasm2-xbox360.pkz";
        const auto output = directory / "tasm2-xbox360-saved.pkz";
        WriteFile(input, BUCompress::Compress(expected, options));
        Check(session.Load(input.u8string()), "TASM2 Xbox 360 fixture should load");
        Check(session.Save(output.u8string()), "TASM2 Xbox 360 fixture should save");
        const auto bytes = ReadFile(output);
        BUDecompress decoder;
        decoder.ParseHeader(bytes.data(), bytes.size());
        Check(decoder.mCompHeader.bigEndian && decoder.mCompHeader.wideOffsets && decoder.mCompHeader.lookupFirst,
              "Save should retain the Xbox 360 wide lookup-first container");
        Check(BUDecompress::Decompress(bytes) == expected, "The Xbox 360 package payload changed");

        const auto raw = directory / "tasm2-xbox360.pak";
        const auto* selection = session.selected;
        Check(session.Save(raw.u8string(), PackageSession::SaveFormat::Decompressed),
              "TASM2 Xbox 360 fixture should save decompressed");
        Check(!session.package->wasCompressed && session.path == raw.u8string() && session.selected == selection,
              "Decompressed save should update the session and retain the selection");
        Check(ReadFile(raw) == expected && ReadFile(output) == bytes, "Decompressed save changed the payload or source");
        Check(session.Save(raw.u8string()) && ReadFile(raw) == expected, "Subsequent save should stay decompressed");
        Check(session.Load(raw.u8string()) && !session.package->wasCompressed &&
              session.package->rootChunks.front().HasWideLength(), "The decompressed package should reopen");
    }

    void TasmXbox360SplitMipTest()
    {
        const std::vector<uint8_t> pixels(32 * 32 * 4, 177);
        const auto source = RZTexture::FromRGBA8("split-mip", pixels.data(), 32, 32);
        const size_t split = source.gpuData.size() / 2;

        auto root = CMChunk::Container(Root, 1);
        auto library = CMChunk::Container(Gen_TextureLibrary, 2);
        auto resource = CMChunk::Container(GenSub_Resource, 1);
        const auto header = [&](uint64_t offset) {
            return CMChunkResourceHeader::Build(source.nameCRC, kCMResourceType_Texture,
                                                source.languageMask, 0, offset, 0, source.name);
        };
        resource.AddChild(header(0));
        auto metadata = CMChunk::Container(Texture, 7);
        auto highOffset = CMChunk::Leaf(Texture_Header, 1, {});
        highOffset.Append<uint32_t>(0);
        metadata.AddChild(std::move(highOffset));
        resource.AddChild(std::move(metadata));
        library.AddChild(std::move(resource));
        root.AddChild(std::move(library));

        auto high = CMChunk::Container(Gen_TextureHiMips, 1);
        high.AddChild(header(0));
        high.AddChild(CMChunk::Leaf(Texture_HiMips, 1, {source.gpuData.begin(), source.gpuData.begin() + split}));
        auto post = CMChunk::Container(Gen_PostLoadData, 1);
        post.AddChild(header(0));
        auto data = CMChunk::Leaf(Texture_Data, 9, {});
        data.Append<uint32_t>(uint32_t(split));
        data.data.resize(16);
        CMChunk descriptor;
        source.desc.Write(descriptor);
        data.data.insert(data.data.end(), descriptor.data.begin(), descriptor.data.end() - 12);
        data.data.insert(data.data.end(), source.gpuData.begin() + split, source.gpuData.end());
        post.AddChild(std::move(data));

        const auto postOffset = root.SerializedSize();
        const auto highMipOffset = postOffset + post.SerializedSize();
        auto& entry = root.children.front().children.front();
        entry.children.front() = header(postOffset);
        high.children.front() = header(postOffset);
        post.children.front() = header(postOffset);
        auto& offset = entry.children.back().children.front();
        offset.data.clear();
        offset.Append<uint32_t>(uint32_t(highMipOffset));

        PKPackage fixture;
        fixture.rootChunks = {std::move(root), std::move(post), std::move(high)};
        PKPackage package;
        package.ReadFromMemoryAutoEndian(fixture.Serialize());
        auto texture = RZTexture::Load(package, RZTexture::Headers(package).front());
        Check(texture.DecodeLevel0() == pixels, "TASM Xbox 360 split mips decoded incorrectly");

        const std::vector<uint8_t> replacement(pixels.size(), 93);
        texture.Reencode(replacement.data(), 32, 32);
        texture.Store(package);
        package.rootChunks.front().AddChild(CMChunk::Leaf(Gen_LevelHeader, 3, std::vector<uint8_t>(16)));
        RelayoutPackage(package);
        PKPackage reopened;
        reopened.ReadFromMemoryAutoEndian(package.Serialize());
        Check(RZTexture::Load(reopened, RZTexture::Headers(reopened).front()).DecodeLevel0() == replacement,
              "TASM Xbox 360 replacement or relocated high mip offset was lost");
    }

    void MergeTests(const std::filesystem::path& directory)
    {
        PKPackageBuilder builder;
        builder.packageId = 1;
        const std::vector<uint8_t> pixels(16 * 16 * 4, 255);
        for (const auto* name : {"common", "original"})
            builder.textures.push_back(RZTexture::FromRGBA8(name, pixels.data(), 16, 16));
        const auto first = (directory / "base.pak").u8string();
        builder.Build().WriteToFile(first);
        builder.textures.back() = RZTexture::FromRGBA8("donor", pixels.data(), 16, 16);
        const auto donor = (directory / "incoming.pkz").u8string();
        builder.Build().WriteToFile(donor, true);

        PackageSession session;
        Check(session.Load(first) && session.Merge(donor), "Could not merge a compressed donor");
        Check(session.dirty && session.path == first && !session.package->wasCompressed, "Merge replaced destination state");
        const auto destination = (directory / "merged.pak").u8string();
        Check(session.Save(destination) && session.Load(destination), "Merged package did not round-trip");
        const auto headers = RZTexture::Headers(*session.package);
        Check(headers.size() == 3 && headers[2].GetName() == "donor", "Merge lost or duplicated resources");
        for (const auto& header : headers)
            Check(RZTexture::Load(*session.package, header).DecodeLevel0() == pixels, "Merged texture offset is stale");
        const auto before = session.package->Serialize();
        const auto revision = session.revision;
        Check(session.Merge(donor) && !session.dirty && revision == session.revision &&
              session.package->Serialize() == before, "Repeating the merge changed the package");
        builder.isLittleEndian = true;
        builder.Build().WriteToFile(donor);
        Check(!session.Merge(donor) && !session.dirty && revision == session.revision &&
              session.package->Serialize() == before, "Incompatible merge modified the destination");
    }

    void StringTests(const std::filesystem::path& directory)
    {
        for (bool little : {false, true})
        {
            const auto path = directory / (little ? "strings.pkz" : "strings.pak");
            PKPackageBuilder builder;
            builder.packageId = 3;
            builder.isLittleEndian = little;
            RZStringTable table;
            table.name = "subtitles";
            auto& line = table.Add("line", u"Opening");
            line.subs.push_back({0, 1.5f, 3.0f, u"Closing"});
            builder.stringTables.push_back(table);
            const std::vector<uint8_t> pixels(16 * 16 * 4, 255);
            builder.textures.push_back(RZTexture::FromRGBA8("subtitle-background", pixels.data(), 16, 16));
            builder.Build().WriteToFile(path.u8string(), little);
            PackageSession session;
            Check(session.Load(path.u8string()), "Could not load subtitles");
            const auto originalOffset = RZTexture::Headers(*session.package).at(0).GetDataOffset();
            Check(originalOffset % 4 == 0, "Fixture texture post-load chunk should start aligned");
            session.selected = session.package->FindChunkIf([](const CMChunk& c) { return c.GetMaskedID() == StringTable_Data; });
            EditString(session, 0, 1, u8"Fin — 日本語 🌍");
            Check(session.dirty && session.Save(path.u8string()) && session.Load(path.u8string()), "Subtitle edit did not save");
            PKPackage saved;
            saved.ReadFromMemoryAutoEndian(ReadFile(path));
            const auto texture = RZTexture::Headers(saved).at(0);
            const auto movedOffset = texture.GetDataOffset();
            Check(movedOffset != originalOffset, "Subtitle edit did not move the texture post-load chunk");
            if (!little)
                Check(movedOffset % 4 == 0, "Subtitle edit misaligned the Xbox texture post-load chunk");
            Check(RZTexture::Load(saved, texture).DecodeLevel0() == pixels, "Subtitle edit left a stale texture offset");
            session.selected = session.package->FindChunkIf([](const CMChunk& c) { return c.FindChild(StringTable) != nullptr; });
            const auto edited = ReadStringTable(*SelectedStringTable(session)).entries.at(0);
            Check(edited.nameCRC == table.entries[0].nameCRC && edited.subs.size() == 2 &&
                  edited.subs[0].text == u"Opening" && edited.subs[1].text == u"Fin — 日本語 🌍" &&
                  edited.subs[1].startTime == 1.5f && edited.subs[1].endTime == 3.0f,
                  "String edit changed the key, timing or Unicode text");
            EditString(session, 0, 1, u8"Fin — 日本語 🌍");
            Check(!session.dirty, "Unchanged string marked the package dirty");
            EditString(session, 0, 0, "");
            Check(ReadStringTable(*SelectedStringTable(session)).entries[0].Text().empty(), "Could not clear string");
        }
    }

    void PackageCatalogTests()
    {
        for (bool wide : {false, true})
        {
            auto catalog = CMChunk::Container(Gen_PackagesInfo, 1, wide);
            const auto add = [&](uint32_t id, const char* name, std::initializer_list<uint16_t> dependencies) {
                auto entry = CMChunk::Leaf(PackageInfo, wide ? 3 : 1, {}, wide);
                entry.Append(id);
                entry.AppendBytes(name, std::char_traits<char>::length(name));
                entry.data.resize(132);
                entry.Append<uint32_t>(static_cast<uint32_t>(dependencies.size()));
                for (uint16_t dependency : dependencies)
                    entry.Append(dependency);
                entry.data.resize(wide ? 164 : 152);
                catalog.AddChild(std::move(entry));
            };
            add(10, "Section", {2, 3});
            add(3, "Audio", {1});
            add(2, "Common", {1});
            add(1, "Main", {});
            const auto decoded = PackageCatalog::Read(catalog);
            Check(decoded.roots == std::vector<uint32_t>{1} &&
                  decoded.LoadOrder(10) == std::vector<uint32_t>({1, 2, 3, 10}), "Wrong catalog dependency order");
            Check(decoded.entries.at(10).dependencies == std::vector<uint32_t>({2, 3}) &&
                  decoded.entries.at(2).children == std::vector<uint32_t>{10}, "Catalog lost a dependency");
            add(1, "Duplicate", {});
            bool rejected = false;
            try { PackageCatalog::Read(catalog); }
            catch (const std::runtime_error&) { rejected = true; }
            Check(rejected, "Catalog accepted duplicate package IDs");
        }
    }

    void FailureTests(PackageSession& session, const std::filesystem::path& directory)
    {
        const PKPackage* previous = session.package.get();
        const CMChunk* previousSelection = session.selected;
        const auto invalid = directory / "invalid.pak";
        std::ofstream(invalid, std::ios::binary).put('x');
        Check(!session.Load(invalid.u8string()), "Invalid package should fail");
        Check(!session.error.empty(), "Load failure should explain the error");
        Check(session.package.get() == previous && session.selected == previousSelection, "Failed load discarded previous package");
        Check(!session.Load((directory / "missing.pkz").u8string()), "Missing file should fail");
    }

    void BackgroundLoadTests(PackageSession& session, const std::filesystem::path& directory)
    {
        PKPackage emptyLeaf;
        emptyLeaf.isLittleEndian = true;
        emptyLeaf.rootChunks.push_back(CMChunk::Leaf(CMChunkTypes::Root, 1, {}));
        const auto leafPath = directory / "empty-leaf.pak";
        const auto invalid = directory / "invalid.pak";
        emptyLeaf.WriteToFile(leafPath.u8string());
        Check(session.Load(leafPath.u8string()) && session.package->isLittleEndian, "Empty leaf byte order detection failed");

        Check(session.BeginLoad(leafPath.u8string()) && session.IsLoading(), "Loading state missing");
        Check(!session.BeginLoad(invalid.u8string()), "Overlapping load should be rejected");
        FinishLoad(session);
        Check(session.package && session.error.empty(), "Background load failed");

        const PKPackage* previous = session.package.get();
        Check(session.BeginLoad(invalid.u8string()), "Failed to start background load");
        FinishLoad(session);
        Check(session.package.get() == previous && !session.error.empty(), "Background failure discarded previous package");
    }
}

int main(int argc, char** argv)
{
    try
    {
        Check(argc == 2, "Expected fixture directory");
        const auto directory = std::filesystem::u8path(argv[1]);
        std::filesystem::create_directories(directory);
        PackageSession session;
        ByteOrderAndCompressionTests(session, directory);
        Tasm2Xbox360SaveTest(session, directory);
        TasmXbox360SplitMipTest();
        PackageCatalogTests();
        FailureTests(session, directory);
        BackgroundLoadTests(session, directory);
        MergeTests(directory);
        StringTests(directory);
        std::cout << "Package loading checks passed\n";
        return 0;
    }
    catch (const std::exception& ex)
    {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
