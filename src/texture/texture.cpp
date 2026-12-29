#include "texture/texture.h"
#include "platform/platform.h"
#include "package/package_layout.h"
#include "render/gl.h"
#include "ui/widgets.h"
#include "BaseUtils/BUPng.h"
#include "imgui.h"
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace
{
    bool IsDds(const std::vector<uint8_t>& bytes)
    {
        return bytes.size() >= 4 && BUDds::ReadU32LE(bytes.data()) == BUDds::FourCC('D', 'D', 'S', ' ');
    }

    std::vector<uint8_t> ResizeNearest(const BUPng::Image& image, uint32_t width, uint32_t height)
    {
        std::vector<uint8_t> rgba(size_t(width) * height * 4);
        for (uint32_t y = 0; y < height; ++y)
        {
            const size_t sourceRow = size_t(y) * image.height / height * image.width;
            for (uint32_t x = 0; x < width; ++x)
            {
                const size_t source = (sourceRow + size_t(x) * image.width / width) * 4;
                std::copy_n(image.rgba.data() + source, 4, rgba.data() + (size_t(y) * width + x) * 4);
            }
        }
        return rgba;
    }

    bool PrepareDimensions(RZTexture& texture, uint32_t width, uint32_t height)
    {
        auto& desc = texture.desc;
        if (width == texture.PreviewWidth() && height == desc.height)
            return false;
        if (desc.UsesSplitMipLayout())
            throw std::runtime_error("Split-mip Xbox 360 texture replacements must keep the original dimensions.");
        if (!desc.Is2D())
            throw std::runtime_error("Cubemaps and volume textures require their original dimensions.");
        if (!width || !height || width > kMaxTextureSize || height > kMaxTextureSize)
            throw std::runtime_error("Width and height must be between 1 and 4096.");
        desc.width = width;
        desc.height = height;
        uint32_t maxMips = 1;
        for (uint32_t side = std::max(width, height); side > 1; side >>= 1)
            ++maxMips;
        desc.mipLevels = std::clamp(desc.mipLevels, 1u, maxMips);
        if (desc.IsPC())
        {
            auto image = BUDds::Decode(texture.gpuData);
            image.width = width;
            image.height = height;
            image.levels.clear();
            for (uint32_t i = 0; i < desc.mipLevels; ++i)
            {
                const size_t bytes = image.fourCC ? BUDds::LevelSize(width, height, image.blockBytes)
                                                  : size_t(width) * height * (image.bitCount / 8);
                image.levels.push_back({width, height, std::vector<uint8_t>(bytes)});
                width = std::max(1u, width / 2);
                height = std::max(1u, height / 2);
            }
            texture.gpuData = BUDds::Encode(image);
        }
        else
        {
            desc.UpdateLowHeader();
            texture.gpuData.resize(desc.Layout().Total());
        }
        return true;
    }

    void StoreReplacement(PackageSession& session, const CMChunkResourceHeader& header, RZTexture& texture,
        bool resized)
    {
        auto& package = *session.package;
        if (!resized)
            texture.Store(package);
        else
        {
            auto* resource = const_cast<CMChunk*>(FindLibraryResource(package, header));
            auto* post = package.FindRootAtOffset(header.GetDataOffset());
            auto* data = post ? post->FindChild(Texture_Data) : nullptr;
            if (!resource || !data)
                throw std::runtime_error("Cannot find the selected texture's package data.");
            auto payload = texture.BuildTextureData(package.isLittleEndian).data;
            if (texture.desc.IsPC())
            {
                const uint32_t wrapperSize = uint32_t(texture.gpuData.size() + 4);
                for (int i = 0; i < 4; ++i)
                    payload[i] = uint8_t(wrapperSize >> (8 * i));
            }
            const uint32_t crc = RZTexture::PostLoadCRC(payload, package.isLittleEndian);
            auto* libraryHeader = resource->FindChild(GenSub_ResourceHeader);
            auto* postHeader = post->FindChild(GenSub_ResourceHeader);
            std::vector<CMChunk*> checksums;
            for (auto* chunk : {libraryHeader, postHeader})
                if (chunk && !(texture.desc.IsPC() && chunk->version <= 3 &&
                               CMChunkResourceHeader(*chunk).GetPostLoadDataCRC() == 0))
                    checksums.push_back(chunk);
            data->data.swap(payload);
            try
            {
                RelayoutPackage(package);
            }
            catch (...)
            {
                data->data.swap(payload);
                throw;
            }
            for (auto* chunk : checksums)
                CMChunkResourceHeader::SetPostLoadDataCRC(*chunk, crc);
        }
        session.MarkEdited("Texture replaced. Save the package to write to disk.", header);
    }

    void DrawCheckerboard(const ImVec2& origin, const ImVec2& size)
    {
        constexpr float tile = 16;
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        for (int row = 0; row * tile < size.y; ++row)
            for (int column = 0; column * tile < size.x; ++column)
            {
                const ImVec2 min(origin.x + column * tile, origin.y + row * tile);
                const ImVec2 max(origin.x + std::min((column + 1) * tile, size.x), origin.y + std::min((row + 1) * tile, size.y));
                drawList->AddRectFilled(min, max, (row + column) % 2 ? IM_COL32(215, 215, 215, 255) : IM_COL32(240, 240, 240, 255));
            }
    }
}

CMChunkResourceHeader SelectedTextureHeader(const PackageSession& session)
{
    const auto header = session.SelectedResource();
    if (!header || header->GetResourceType() != kCMResourceType_Texture)
        throw std::runtime_error("Select a texture first.");
    return *header;
}

RZTexture SelectedTexture(const PackageSession& session)
{
    return RZTexture::Load(*session.package, SelectedTextureHeader(session));
}

BUPng::Image DecodeTextureImage(const std::vector<uint8_t>& file)
{
    if (IsDds(file))
    {
        const auto image = BUDds::Decode(file);
        if (image.volume || image.cubemap)
            throw std::runtime_error("Use texture replacement to import a volume or cubemap DDS.");
        return {image.width, image.height, BUDds::DecodeRGBA8(image)};
    }
    return BUPng::Decode(file);
}

const char* ImageFormatFilter(ImageFormat format)
{
    return format == ImageFormat::Dds ? "DDS texture" : format == ImageFormat::Bmp ? "BMP image" : "PNG image";
}

const char* ImageFormatExtension(ImageFormat format)
{
    return format == ImageFormat::Dds ? "dds" : format == ImageFormat::Bmp ? "bmp" : "png";
}

std::vector<uint8_t> EncodeImage(ImageFormat format, const uint8_t* rgba, uint32_t width, uint32_t height)
{
    if (format == ImageFormat::Dds)
        throw std::runtime_error("Encode DDS files from the package texture.");
    return format == ImageFormat::Bmp ? BUPng::EncodeBmpRGBA8(rgba, width, height)
                                      : BUPng::EncodeRGBA8(rgba, width, height);
}

void ExtractTexture(const PKPackage& package, const CMChunkResourceHeader& header, const std::string& path)
{
    const RZTexture texture = RZTexture::Load(package, header);
    auto extension = std::filesystem::u8path(path).extension().u8string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return std::tolower(c); });
    if (extension == ".dds")
        WriteFile(std::filesystem::u8path(path), texture.ToDds());
    else
    {
        const auto rgba = texture.DecodeLevel0();
        const auto format = extension == ".bmp" ? ImageFormat::Bmp : ImageFormat::Png;
        WriteFile(std::filesystem::u8path(path), EncodeImage(format, rgba.data(), texture.PreviewWidth(), texture.desc.height));
    }
}

void ReplaceTexture(PackageSession& session, const CMChunkResourceHeader& header, const std::string& path,
    uint32_t width, uint32_t height)
{
    const auto bytes = ReadFile(std::filesystem::u8path(path));
    if (!IsDds(bytes))
    {
        ReplaceTexture(session, header, DecodeTextureImage(bytes), width, height);
        return;
    }
    if (!session.package || header.GetResourceType() != kCMResourceType_Texture)
        throw std::runtime_error("Select a texture first.");
    RZTexture texture = RZTexture::Load(*session.package, header);
    const bool resized = PrepareDimensions(texture, width, height);
    texture.ReplaceDds(bytes);
    StoreReplacement(session, header, texture, resized);
}

void ReplaceTexture(PackageSession& session, const CMChunkResourceHeader& header, const BUPng::Image& image,
    uint32_t width, uint32_t height)
{
    if (!width || !height || width > kMaxTextureSize || height > kMaxTextureSize)
        throw std::runtime_error("Width/height must be between 1 and 4096.");
    if (!session.package || header.GetResourceType() != kCMResourceType_Texture)
        throw std::runtime_error("Select a texture first.");
    RZTexture texture = RZTexture::Load(*session.package, header);
    if (!image.width || !image.height || uint64_t(image.width) * image.height > image.rgba.size() / 4)
        throw std::runtime_error("Incomplete replacement image.");
    const bool resized = PrepareDimensions(texture, width, height);
    if (image.width == width && image.height == height)
        texture.Reencode(image.rgba.data(), width, height);
    else
    {
        const auto rgba = ResizeNearest(image, width, height);
        texture.Reencode(rgba.data(), width, height);
    }
    StoreReplacement(session, header, texture, resized);
}

void DrawFittedTexture(unsigned int texture, uint32_t width, uint32_t height)
{
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const float scale = std::min({1.0f, available.x / width, available.y / height});
    if (scale <= 0)
        return;
    const ImVec2 size(width * scale, height * scale);
    const ImVec2 cursor = ImGui::GetCursorPos();
    ImGui::SetCursorPos(ImVec2(cursor.x + (available.x - size.x) / 2, cursor.y + (available.y - size.y) / 2));
    DrawCheckerboard(ImGui::GetCursorScreenPos(), size);
    ImGui::Image(static_cast<ImTextureID>(texture), size);
}

TexturePreview::~TexturePreview()
{
    Clear();
}

void TexturePreview::Update(const PackageSession& session)
{
    const SelectionKey key = SelectionKey::Of(session);
    if (key == shown)
        return;
    Clear();
    shown = key;
    if (!key.package || !key.chunk)
        return;
    try
    {
        const auto resource = session.SelectedResource();
        if (!resource || resource->GetResourceType() != kCMResourceType_Texture)
            return;
        active = true;
        name = resource->GetName();
        const RZTexture decoded = RZTexture::Load(*key.package, *resource);
        descriptor = decoded.desc;
        Upload(decoded);
    }
    catch (const std::exception& ex)
    {
        active = true;
        error = ex.what();
    }
}

void TexturePreview::Upload(const RZTexture& decoded)
{
    GLint maximum = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maximum);
    const GLint width = GLint(descriptor.PreviewWidth()), height = GLint(descriptor.height);
    if (!width || !height || width > maximum || height > maximum)
        throw std::runtime_error("Texture dimensions exceed the renderer's limits.");
    const auto rgba = decoded.DecodeLevel0();
    if (rgba.size() != size_t(width) * height * 4)
        throw std::runtime_error("Texture decoder returned an unexpected pixel count.");
    texture = CreateRgbaTexture(rgba.data(), width, height, GL_CLAMP_TO_EDGE);
}

void TexturePreview::Clear()
{
    if (texture)
        glDeleteTextures(1, &texture);
    texture = 0;
    shown = {};
    active = false;
    descriptor = {};
    name.clear();
    error.clear();
}

void TexturePreview::Draw() const
{
    SelectableText("##Texture name", name);
    if (!error.empty())
    {
        SelectableText("##Preview error", "Preview unavailable: " + error);
        return;
    }
    if (descriptor.IsVolume())
        ImGui::TextDisabled("%u x %u x %u (slices left to right)", descriptor.width, descriptor.height, descriptor.depth);
    else if (descriptor.IsCube())
        ImGui::TextDisabled("%u x %u, six faces: +X -X +Y -Y +Z -Z", descriptor.width, descriptor.height);
    else
        ImGui::TextDisabled("%u x %u", descriptor.width, descriptor.height);

    DrawFittedTexture(texture, descriptor.PreviewWidth(), descriptor.height);
}

void TexturePreview::DrawFields() const
{
    if (!active || !error.empty())
        return;
    FieldRow("Texture", name);
    FieldRow("Width", std::to_string(descriptor.width));
    FieldRow("Height", std::to_string(descriptor.height));
    FieldRow("kind", std::to_string(descriptor.kind));
    FieldRow("flags", HexString(descriptor.flags));
    FieldRow("mipLevels", std::to_string(descriptor.mipLevels));
    FieldRow("depth", std::to_string(descriptor.depth));
    if (descriptor.IsPC())
    {
        FieldRow("Storage", "PC DDS");
        FieldRow("Format",
                 descriptor.d3dFormat == BUDds::kDXT1   ? "BC1 (DXT1)"
                 : descriptor.d3dFormat == BUDds::kDXT3 ? "BC2 (DXT3)"
                 : descriptor.d3dFormat == BUDds::kDXT5 ? "BC3 (DXT5)"
                                                        : "RGB / alpha");
    }
    else
        FieldRow("d3dFormat", HexString(descriptor.d3dFormat));
}
