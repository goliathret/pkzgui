#include "ui/workspace.h"
#include "platform/platform.h"
#include <utility>

namespace
{
    constexpr const char* kDecodingStatus = "Decoding XMA2 with ffmpeg...";
}

bool Workspace::IsBusy() const
{
    return session.IsLoading() || player.IsBusy() || bulkExport.IsRunning();
}

bool Workspace::IsReady() const
{
    return !IsBusy() && !replacement && !extractCounts && !confirmDiscard && session.error.empty();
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
            SavePackage(false);
            break;
        case Command::SaveAs:
            SavePackage(true);
            break;
        case Command::FindPackage:
            focusSearch = true;
            break;
        case Command::ExtractAll:
            BeginExtractAll();
            break;
        case Command::ExtractTexture:
            ExtractSelectedTexture(ImageFormat::Png);
            break;
        case Command::ReplaceTexture:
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
        case Command::ExtractAudio:
            ExtractSelectedAudio();
            break;
        case Command::PlayAudio:
            PlaySelectedAudio();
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
    menu.SetEnabled(Command::ExtractAll, ready && hasPackage);
    menu.SetEnabled(Command::FindPackage, ready && hasPackage);
    for (Command command : {Command::ExtractTexture, Command::ReplaceTexture, Command::ExtractTextureBmp,
             Command::ReplaceTextureBmp})
        menu.SetEnabled(command, textureSelected);
    menu.SetEnabled(Command::ExtractTextureDds, textureSelected);
    menu.SetEnabled(Command::ReplaceTextureDds, textureSelected);
    menu.SetEnabled(Command::ExtractAudio, audioSelected);
    menu.SetEnabled(Command::PlayAudio, audioSelected);
}

void Workspace::PollBackgroundWork()
{
    session.PollLoad();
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
    if (session.IsLoading() && !loggedLoading)
        log.Add("Loading package...");
    loggedLoading = session.IsLoading();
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
    if (key != refreshed)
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
    stringEditor.Update(session);
    texturePreview.Update(session);
    modelPreview.Update(session, texturePreview.IsActive());
    hudPreview.Update(session);
}

void Workspace::OpenPackage()
{
    if (session.dirty && !discardApproved)
    {
        confirmDiscard = true;
        return;
    }
    discardApproved = false;
    const auto path = PickPackage(window);
    if (path.empty())
        return;
    player.Stop();
    session.BeginLoad(path);
}

void Workspace::SavePackage(bool chooseDestination)
{
    if (!session.package)
        return;
    std::string destination = session.path;
    if (chooseDestination || destination.empty())
        destination = PickPackageDestination(window, FileName(session.path));
    if (!destination.empty())
        session.Save(destination);
}

void Workspace::BeginExtractAll()
{
    if (session.package)
        extractCounts = CountExportable(*session.package);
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
    replacement = PendingReplacement{path, width, height, format == ImageFormat::Dds};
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

void Workspace::ExtractSelectedAudio()
{
    RZAudioSample sample = SelectedAudioSample(session);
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
    player.LoadAndPlay(SelectedAudioSample(session));
    session.status = kDecodingStatus;
}
