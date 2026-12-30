#include "mod/mod_preview.h"
#include "render/gl.h"
#include "texture/texture.h"
#include "ui/widgets.h"
#include "imgui.h"

ModPreview::~ModPreview()
{
    Clear();
}

void ModPreview::Clear()
{
    if (texture)
        glDeleteTextures(1, &texture);
    texture = 0;
    shown = {};
    active = false;
    file = nullptr;
    contents = {};
    title.clear();
    error.clear();
}

void ModPreview::Update(const PackageSession& session)
{
    const SelectionKey key = SelectionKey::Of(session);
    if (key == shown)
        return;
    Clear();
    shown = key;
    if (!session.mod || !key.chunk)
        return;
    active = true;
    try
    {
        Show(session);
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
    }
}

void ModPreview::Show(const PackageSession& session)
{
    file = session.mod->Find(session.selected);
    if (!file)
    {
        contents.kind = ModFileContents::Kind::Text;
        title = "mod.toml";
        if (session.selected->GetMaskedID() == Mod_Pack)
            contents.text = ReadModManifest(std::filesystem::u8path(session.path));
        if (!contents.text.empty())
            return;
        title = "Files";
        contents.text = ListModFiles(*session.mod);
        return;
    }
    title = file->path;
    contents.kind = DetectModFileKind(*file);
    contents = LoadModFile(*file);
    if (contents.kind == ModFileContents::Kind::Image)
    {
        const auto& image = contents.image;
        GLint largest = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &largest);
        if (image.width > uint32_t(largest) || image.height > uint32_t(largest))
            throw std::runtime_error("The image is too large to show.");
        texture = CreateRgbaTexture(image.rgba.data(), GLsizei(image.width), GLsizei(image.height), GL_CLAMP_TO_EDGE);
    }
}

Command ModPreview::Draw() const
{
    ImGui::TextWrapped("%s", title.c_str());
    if (!error.empty())
    {
        ImGui::TextWrapped("Preview unavailable: %s", error.c_str());
        return Command::None;
    }
    if (texture)
    {
        ImGui::TextDisabled("%u x %u", contents.image.width, contents.image.height);
        DrawFittedTexture(texture, contents.image.width, contents.image.height);
        return Command::None;
    }
    const bool open = contents.kind == ModFileContents::Kind::Package && ImGui::Button("Open package");
    ImGui::InputTextMultiline("##Mod text", const_cast<char*>(contents.text.c_str()), contents.text.size() + 1,
        ImGui::GetContentRegionAvail(), ImGuiInputTextFlags_ReadOnly);
    return open ? Command::OpenModPackage : Command::None;
}

void ModPreview::DrawFields() const
{
    if (!file)
        return;
    FieldRow("path", file->path);
    FieldRow("kind", ModFileKindName(contents.kind));
    FieldRow("size", std::to_string(file->chunk->data.size()));
    FieldRow("CRC-32", file->intact ? "correct" : "wrong, the game ignores this file");
}
