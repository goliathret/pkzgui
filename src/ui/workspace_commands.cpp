#include "ui/workspace.h"
#include "platform/platform.h"
#include "Formats/EOT/Xbox360.h"
#include "Formats/TASM/PC.h"
#include "Formats/TASM/Xbox360.h"
#include "Formats/TASM2/PC.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <utility>

namespace
{
    constexpr const char* kDecodingStatus = "Decoding XMA2 with ffmpeg...";

    std::string PackageTitle(const PackageSession& session)
    {
        const auto& package = *session.package;
        std::string platform;
        if (const auto* context = package.FindChunk(Gen_ExportContext))
        {
            const auto quality = std::find(context->data.begin(), context->data.end(), 0);
            if (quality != context->data.end())
            {
                const auto start = std::next(quality);
                platform.assign(start, std::find(start, context->data.end(), 0));
            }
        }
        if (!package.isLittleEndian && package.rootChunks.front().HasWideLength() && platform == "Xbox360")
            return "The Amazing Spider-Man 2 (Xbox 360)";
        if (const auto* material = package.FindChunk(Geo_MaterialInfo))
        {
            if (package.isLittleEndian && material->version == PKZFormat::TASM2::PC::kMaterialLayout.chunkVersion)
                return "The Amazing Spider-Man 2 (PC)";
            if (package.isLittleEndian && material->version == PKZFormat::TASM::PC::kMaterialLayout.chunkVersion)
                return "The Amazing Spider-Man (PC)";
            if (!package.isLittleEndian && material->version == PKZFormat::TASM::Xbox360::kMaterialLayout.chunkVersion)
                return "The Amazing Spider-Man (Xbox 360)";
            if (!package.isLittleEndian && material->version == PKZFormat::EOT::Xbox360::kMaterialVersion)
                return "Spider-Man: Edge of Time (Xbox 360)";
        }
        return platform.empty() ? "Game title unknown" : "Game title unknown (" + platform + ")";
    }
}

bool Workspace::IsBusy() const
{
    return incomingPackage.IsLoading() || player.IsBusy() || bulkExport.IsRunning();
}

bool Workspace::IsReady() const
{
    return !IsBusy() && !replacement && !modelPicture && !extractCounts && !sceneDependencyDialog && !referenceDependencyDialog && session.error.empty();
}

void Workspace::Execute(Command command)
{
    if (command == Command::None || !IsReady())
        return;
    try
    {
        switch (command)
        {
        case Command::OpenPackage:
            OpenPackage();
            break;
        case Command::MergePackage:
        {
            const auto path = PickPackage(window);
            if (!path.empty())
                session.Merge(path);
            break;
        }
        case Command::Save:
        case Command::SaveAs:
        case Command::SaveDecompressed:
            SavePackage(command);
            break;
        case Command::FindInPackage:
            focusSearch = true;
            break;
        case Command::OpenModPackage:
            OpenModPackage();
            break;
        case Command::ExtractModFile:
            ExtractSelectedModFile();
            break;
        case Command::ExtractAll:
            BeginExtractAll();
            break;
        case Command::ExtractTexturePng:
            ExtractSelectedTexture(ImageFormat::Png);
            break;
        case Command::ReplaceTexturePng:
            BeginTextureReplacement(ImageFormat::Png);
            break;
        case Command::ExtractTextureBmp:
            ExtractSelectedTexture(ImageFormat::Bmp);
            break;
        case Command::ReplaceTextureBmp:
            BeginTextureReplacement(ImageFormat::Bmp);
            break;
        case Command::ExtractTextureDds:
            ExtractSelectedTexture(ImageFormat::Dds);
            break;
        case Command::ReplaceTextureDds:
            BeginTextureReplacement(ImageFormat::Dds);
            break;
        case Command::PutPictureOnModel:
            modelPicture = BeginModelPicture(session);
            break;
        case Command::ExtractAudio:
            ExtractSelectedAudio();
            break;
        case Command::PlayAudio:
            PlaySelectedAudio();
            break;
        case Command::PlayCutscene:
            PlayCutscene();
            break;
        default:
            break;
        }
    }
    catch (const std::exception& ex)
    {
        session.error = ex.what();
    }
}

void Workspace::UpdateMenus(AppMenu& menu) const
{
    const bool ready = IsReady();
    const bool hasPackage = session.package != nullptr;
    const bool textureSelected = ready && texturePreview.IsActive() && resource &&
        resource->GetResourceType() == kCMResourceType_Texture;
    const bool audioSelected = ready && audio.has_value();
    menu.SetEnabled(Command::OpenPackage, ready);
    menu.SetEnabled(Command::MergePackage, ready && hasPackage);
    menu.SetEnabled(Command::Save, ready && hasPackage);
    menu.SetEnabled(Command::SaveAs, ready && hasPackage);
    menu.SetEnabled(Command::SaveDecompressed, ready && hasPackage);
    menu.SetEnabled(Command::ExtractAll, ready && hasPackage);
    menu.SetEnabled(Command::ExtractModFile, ready && session.mod && session.mod->Find(session.selected));
    menu.SetEnabled(Command::FindInPackage, ready && hasPackage);
    for (Command command : {Command::ExtractTexturePng, Command::ReplaceTexturePng, Command::ExtractTextureBmp,
             Command::ReplaceTextureBmp})
        menu.SetEnabled(command, textureSelected);
    menu.SetEnabled(Command::ExtractTextureDds, textureSelected);
    menu.SetEnabled(Command::ReplaceTextureDds, textureSelected);
    menu.SetEnabled(Command::PutPictureOnModel,
        ready && hasPackage && !session.package->isLittleEndian && modelPreview.IsActive() && resource &&
            resource->GetResourceType() == kCMResourceType_Geometry);
    menu.SetEnabled(Command::ExtractAudio, audioSelected);
    menu.SetEnabled(Command::PlayAudio, audioSelected);
}

void Workspace::PollBackgroundWork()
{
    if (incomingPackage.IsLoading())
    {
        incomingPackage.PollLoad();
        if (!incomingPackage.IsLoading())
        {
            if (incomingPackage.package)
                AddPackage(std::move(incomingPackage), focusIncomingPackage);
            else
                session.error = std::move(incomingPackage.error);
            incomingPackage = {};
        }
    }
    if (!session.error.empty())
        pendingCatalogPackages.clear();
    if (!IsBusy() && !pendingCatalogPackages.empty())
    {
        auto path = std::move(pendingCatalogPackages.front());
        pendingCatalogPackages.pop_front();
        BeginPackageLoad(path, pendingCatalogPackages.empty());
    }
    player.Poll(session.status, session.error);
    if (auto result = bulkExport.Poll())
    {
        for (const std::string& failure : result->failures)
            log.Add("Extract all: " + failure);
        session.status = (result->cancelled ? "Extraction cancelled after " : "Extracted ") +
            std::to_string(result->written) + " file(s)" +
            (result->failures.empty() ? "" : ", " + std::to_string(result->failures.size()) + " failed (see Debug log)");
    }
    LogSessionChanges();
}

void Workspace::LogSessionChanges()
{
    if (session.status != loggedStatus)
        LogStatusNow();
    if (incomingPackage.IsLoading() && !loggedLoading)
        log.Add("Loading package...");
    loggedLoading = incomingPackage.IsLoading();
    if (session.error != loggedError)
    {
        if (!session.error.empty())
            log.Add("Error: " + session.error);
        loggedError = session.error;
    }
}

void Workspace::LogStatusNow()
{
    log.Add(session.status);
    loggedStatus = session.status;
}

void Workspace::RefreshSelection()
{
    const SelectionKey key = SelectionKey::Of(session);
    const bool changed = key != refreshed;
    if (changed)
    {
        refreshed = key;
        resource.reset();
        audio.reset();
        audioError.clear();
        player.Stop();
        if (key.package && key.chunk)
        {
            try
            {
                resource = session.SelectedResource();
                if (IsAudioSelection(session, resource))
                    audio = SelectedAudioSample(session);
            }
            catch (const std::exception& ex)
            {
                audioError = ex.what();
            }
        }
    }
    const auto dependencies = DependencyPackages();
    const bool refreshAssets = changed || packageListChanged;
    if (refreshAssets)
    {
        packageListChanged = false;
        scenePreview.Update(session, resource, dependencies);
        if (changed && !audio && audioError.empty())
            try { audio = scenePreview.AudioSample(); }
            catch (const std::exception& ex) { audioError = ex.what(); }
    }
    stringEditor.Update(session);
    texturePreview.Update(session);
    modelPreview.Update(session, texturePreview.IsActive(), dependencies);
    hudPreview.Update(session, dependencies);
    modPreview.Update(session);
    if (refreshAssets)
        RefreshAssetReferences(changed, dependencies);
}

const PackageSession& Workspace::PackageAt(size_t index) const
{
    return index == focusedPackage ? session : packages.at(index).session;
}

bool Workspace::HasUnsavedPackages() const
{
    return session.dirty || std::any_of(packages.begin(), packages.end(),
        [](const auto& slot) { return slot.session.dirty; });
}

bool Workspace::IsPackageOpen(const std::string& path) const
{
    return session.path == path || std::any_of(packages.begin(), packages.end(),
        [&](const auto& slot) { return slot.session.path == path; });
}

std::optional<size_t> Workspace::FindOpenPackage(const std::string& path) const
{
    for (size_t i = 0; i < packages.size(); ++i)
    {
        const auto& opened = PackageAt(i).path;
        if (opened.empty())
            continue;
        std::error_code error;
        if (opened == path || std::filesystem::equivalent(std::filesystem::u8path(opened), std::filesystem::u8path(path), error))
            return i;
    }
    return std::nullopt;
}

void Workspace::BeginPackageLoad(const std::string& path, bool focus)
{
    if (path.empty() || IsBusy())
        return;
    if (const auto index = FindOpenPackage(path))
    {
        if (focus)
            requestedPackage = *index;
        return;
    }
    focusIncomingPackage = focus;
    if (!incomingPackage.BeginLoad(path))
        session.error = incomingPackage.error;
}

void Workspace::AddPackage(PackageSession loaded, bool focus)
{
    if (const auto* root = loaded.package->FindRoot(Root))
        if (const auto* catalogChunk = root->FindChild(Gen_PackagesInfo))
            loaded.selected = catalogChunk;
    auto title = PackageTitle(loaded);
    log.Add(loaded.status);
    if (packages.empty())
    {
        session = std::move(loaded);
        loggedStatus = session.status;
        packages.push_back({{}, std::move(title), {}});
    }
    else
    {
        packages.push_back({std::move(loaded), std::move(title), {}});
        if (focus)
            FocusPackage(packages.size() - 1);
    }
    packageListChanged = revealFocusedPackage = true;
}

void Workspace::FocusPackage(size_t index)
{
    if (index == focusedPackage)
        return;
    auto& previous = packages[focusedPackage];
    previous.search = searchText;
    previous.session = std::move(session);
    auto& next = packages[index];
    focusedPackage = index;
    session = std::move(next.session);
    loggedStatus = session.status;
    std::snprintf(searchText, sizeof(searchText), "%s", next.search.c_str());
    tree = {};
    tree.reveal = !searchText[0];
    focusSearch = false;
    followResult = -1;
    pendingTextureReference.reset();
    revealFocusedPackage = true;
}

std::vector<const PKPackage*> Workspace::DependencyPackages() const
{
    std::vector<const PKPackage*> result;
    if (!session.package || packages.empty())
        return result;
    const auto& currentTitle = packages[focusedPackage].title;
    for (const auto& slot : packages)
        if (const auto* other = slot.session.package.get(); other && !other->rootChunks.empty() &&
            (currentTitle == slot.title || currentTitle.rfind("Game title unknown", 0) == 0 ||
             slot.title.rfind("Game title unknown", 0) == 0) &&
            !session.package->rootChunks.empty() && other->isLittleEndian == session.package->isLittleEndian &&
            other->rootChunks.front().HasWideLength() == session.package->rootChunks.front().HasWideLength())
            result.push_back(other);
    return result;
}

void Workspace::OpenPackage(bool focus)
{
    BeginPackageLoad(PickPackage(window), focus);
}

void Workspace::OpenModPackage()
{
    const auto* file = session.mod ? session.mod->Find(session.selected) : nullptr;
    if (!file || IsBusy())
        return;
    focusIncomingPackage = true;
    if (!incomingPackage.BeginLoad(file->chunk->data, {{}, FileName(file->path), session.path}))
        session.error = incomingPackage.error;
}

void Workspace::ExtractSelectedModFile()
{
    const auto* file = session.mod ? session.mod->Find(session.selected) : nullptr;
    if (!file)
        throw std::runtime_error("Select a file of a mod first.");
    const std::string name = SanitizeFileName(FileName(file->path));
    const size_t dot = name.rfind('.');
    const auto path = PickSaveFile(window, ModFileKindName(DetectModFileKind(*file)),
        dot == std::string::npos ? "bin" : name.c_str() + dot + 1, name);
    if (path.empty())
        return;
    ExtractModFile(*file, std::filesystem::u8path(path));
    session.status = "Extracted " + path;
}

void Workspace::SavePackage(Command command)
{
    if (!session.package)
        return;
    std::string destination = session.path;
    const bool decompress = command == Command::SaveDecompressed;
    if (decompress)
    {
        auto name = std::filesystem::u8path(session.path).filename();
        destination = PickSaveFile(window, "Decompressed package", "pak", name.replace_extension(".pak").u8string());
    }
    else if (command == Command::SaveAs || destination.empty())
        destination = PickPackageDestination(window, session.path.empty() ? session.name : FileName(session.path));
    if (destination.empty())
        return;
    if (const auto existing = FindOpenPackage(destination); existing && *existing != focusedPackage)
        session.error = "The destination is already open in another package tab.";
    else
        session.Save(destination, decompress ? PackageSession::SaveFormat::Decompressed : PackageSession::SaveFormat::Preserve);
}

void Workspace::ExportChunk(const CMChunk& chunk)
{
    try
    {
        const char* extension = chunk.GetHasChildren() ? "chunk" : "bin";
        const auto name = resource ? resource->GetName() : ToString(chunk.GetIDToEnum());
        const auto path = PickSaveFile(window, "Chunk data", extension, SanitizeFileName(name) + "." + extension);
        if (path.empty())
            return;
        const auto output = std::filesystem::u8path(path);
        if (chunk.GetHasChildren())
        {
            std::ofstream file(output, std::ios::binary);
            if (!file)
                throw std::runtime_error("Cannot open file for writing: " + path);
            chunk.Write(file, chunk.isLittleEndian);
            file.close();
            if (!file)
                throw std::runtime_error("Failed writing file: " + path);
        }
        else
            WriteFile(output, chunk.data);
        session.status = "Exported " + path;
    }
    catch (const std::exception& ex)
    {
        session.error = ex.what();
    }
}

void Workspace::BeginExtractAll()
{
    if (session.package)
        extractCounts = CountExportable(*session.package, session.Mod());
}

void Workspace::ExtractSelectedTexture(ImageFormat format)
{
    const auto header = SelectedTextureHeader(session);
    const std::string extension = ImageFormatExtension(format);
    const auto path = PickSaveFile(window, ImageFormatFilter(format), extension.c_str(),
        SanitizeFileName(header.GetName()) + "." + extension);
    if (path.empty())
        return;
    ExtractTexture(*session.package, header, path);
    session.status = "Extracted " + path;
}

void Workspace::BeginTextureReplacement(ImageFormat format)
{
    const RZTexture texture = SelectedTexture(session);
    const auto path = PickOpenFile(window, ImageFormatFilter(format), ImageFormatExtension(format));
    if (path.empty())
        return;
    int width = int(texture.PreviewWidth()), height = int(texture.desc.height);
    if (texture.desc.Is2D() && !texture.desc.UsesSplitMipLayout())
    {
        const auto bytes = ReadFile(std::filesystem::u8path(path));
        if (format == ImageFormat::Dds)
        {
            const auto image = BUDds::Decode(bytes);
            width = int(image.width);
            height = int(image.height);
        }
        else
        {
            const auto image = DecodeTextureImage(bytes);
            width = int(image.width);
            height = int(image.height);
        }
    }
    replacement = TextureReplacement{path, width, height, format == ImageFormat::Dds};
}

void Workspace::ApplyTextureReplacement()
{
    try
    {
        ReplaceTexture(session, SelectedTextureHeader(session), replacement->path,
            static_cast<uint32_t>(replacement->width), static_cast<uint32_t>(replacement->height));
        LogStatusNow();
    }
    catch (const std::exception& ex)
    {
        session.error = ex.what();
    }
}

void Workspace::ApplyModelPicture()
{
    try
    {
        PutPictureOnModel(session, *modelPicture);
        LogStatusNow();
    }
    catch (const std::exception& ex)
    {
        session.error = ex.what();
    }
}

void Workspace::ExtractSelectedAudio()
{
    RZAudioSample sample = audio ? *audio : SelectedAudioSample(session);
    const auto path = PickSaveFile(window, "WAV", "wav", SanitizeFileName(sample.name) + ".wav");
    if (path.empty())
        return;
    player.Export(std::move(sample), path);
    session.status = kDecodingStatus;
}

void Workspace::PlaySelectedAudio()
{
    if (player.IsLoaded())
    {
        player.Play();
        return;
    }
    player.LoadAndPlay(audio ? *audio : SelectedAudioSample(session));
    session.status = kDecodingStatus;
}
