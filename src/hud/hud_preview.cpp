#include "hud/hud_preview.h"
#include "Resource/ResourceLookup.h"
#include "render/gl.h"
#include "ui/widgets.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace
{
    void ParseWindow(const CMChunk& node, std::vector<HudPreview::Window2D>& windows)
    {
        const auto* header = node.FindChild(HUD_WindowHeader);
        const auto* quad = node.FindChild(HUD_2DWindow);
        if (!header || header->version != 7 || header->data.size() < 136 ||
            !quad || quad->version != 3 || quad->data.size() < 80)
            return;
        size_t at = 0;
        constexpr uint32_t image2D = 1;
        if (!(header->Read<uint32_t>(at) & image2D))
            return;
        HudPreview::Window2D window;
        at = 12;
        window.x = header->Read<float>(at);
        window.y = header->Read<float>(at);
        window.width = header->Read<float>(at);
        window.height = header->Read<float>(at);
        at = 52;
        for (auto& color : window.cornerColors)
            color = header->Read<float>(at);
        window.rotation = header->Read<float>(at);
        window.pivotX = header->Read<float>(at);
        window.pivotY = header->Read<float>(at);

        at = 0;
        window.textureCRC = quad->Read<uint32_t>(at);
        for (auto& uv : window.uv)
            uv = quad->Read<float>(at);
        for (auto& uv : window.maskUv)
            uv = quad->Read<float>(at);
        window.textureId3 = quad->Read<uint32_t>(at);
        window.maskTextureId = quad->Read<uint32_t>(at);
        window.flags = quad->Read<uint32_t>(at);
        windows.push_back(std::move(window));
    }

    void CollectWindows(const CMChunk& node,
        std::vector<HudPreview::Window2D>& out)
    {
        if (node.GetMaskedID() == HUD_Window)
            ParseWindow(node, out);
        for (const CMChunk& child : node.children)
            CollectWindows(child, out);
    }
}

HudPreview::~HudPreview()
{
    Clear();
}

void HudPreview::Clear()
{
    for (Window2D& w : windows)
    {
        if (w.glTexture)
            glDeleteTextures(1, &w.glTexture);
        w.glTexture = 0;
    }
    windows.clear();
    active = false;
    name.clear();
    error.clear();
    shown = {};
}

void HudPreview::UploadTexture(Window2D& window, const RZTexture& texture)
{
    if (window.glTexture)
        glDeleteTextures(1, &window.glTexture);
    window.glTexture = 0;
    const auto rgba = texture.DecodeLevel0();
    window.textureWidth = texture.desc.width;
    window.textureHeight = texture.desc.height;
    window.glTexture = CreateRgbaTexture(rgba.data(), GLsizei(window.textureWidth), GLsizei(window.textureHeight),
        GL_CLAMP_TO_EDGE);
}

void HudPreview::Load(const PKPackage& package, const CMChunkResourceHeader& resource, const CMChunk* selected)
{
    const ResourceReference identity{resource.GetRawResourceType(), resource.GetCRC()};
    const auto source = ResolveResources(package, {}, {identity}, &resource);
    if (const auto found = source.find(identity.Key()); found != source.end() && found->second)
        CollectWindows(*found->second.chunk, windows);
    else if (selected)
        CollectWindows(*selected, windows);

    std::vector<ResourceReference> textures;
    for (const auto& window : windows)
        textures.push_back({kCMResourceType_Texture, window.textureCRC});
    const auto locations = ResolveResources(package, dependencies, textures, &resource);
    for (auto& window : windows)
    {
        const auto match = locations.find(ResourceReference{kCMResourceType_Texture, window.textureCRC}.Key());
        if (match == locations.end() || !match->second)
            continue;
        try
        {
            const CMChunkResourceHeader header(*match->second.header);
            const auto texture = RZTexture::Load(*match->second.package, header);
            window.textureName = header.GetName();
            UploadTexture(window, texture);
        }
        catch (const std::exception&)
        {
        }
    }
}

void HudPreview::Update(const PackageSession& session, const std::vector<const PKPackage*>& packages)
{
    const SelectionKey key = SelectionKey::Of(session);
    if (key == shown && (!active || dependencies == packages))
        return;
    Clear();
    shown = key;
    dependencies = packages;
    if (!key.package || !key.chunk)
        return;
    try
    {
        const auto resource = session.SelectedResource();
        if (!resource || (resource->GetResourceType() != kCMResourceType_HUD &&
                          resource->GetResourceType() != kCMResourceType_LegacyHUD))
            return;
        active = true;
        name = resource->GetName();
        Load(*key.package, *resource, key.chunk);
        if (windows.empty())
            error = "No 2D HUD windows found.";
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
        active = true;
    }
}

void HudPreview::Draw()
{
    if (!active)
        return;
    if (!error.empty())
    {
        ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "%s", error.c_str());
        return;
    }
    if (windows.empty())
    {
        ImGui::TextDisabled("No 2D windows in this HUD resource.");
        return;
    }

    float minX = windows[0].x, minY = windows[0].y, maxX = windows[0].x + windows[0].width,
        maxY = windows[0].y + windows[0].height;
    for (const Window2D& w : windows)
    {
        minX = std::min(minX, w.x);
        minY = std::min(minY, w.y);
        maxX = std::max(maxX, w.x + w.width);
        maxY = std::max(maxY, w.y + w.height);
    }
    const float contentW = std::max(1.0f, maxX - minX);
    const float contentH = std::max(1.0f, maxY - minY);

    constexpr float kAspect = 16.0f / 9.0f;
    float frameW = contentW;
    float frameH = contentH;
    if (frameW / frameH > kAspect)
        frameH = frameW / kAspect;
    else
        frameW = frameH * kAspect;
    const float frameMinX = minX - (frameW - contentW) * 0.5f;
    const float frameMinY = minY - (frameH - contentH) * 0.5f;

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float scale = std::min(avail.x / frameW, avail.y / frameH) * 0.95f;
    const float drawW = frameW * scale;
    const float drawH = frameH * scale;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float offsetX = origin.x + (avail.x - drawW) * 0.5f;
    const float offsetY = origin.y + (avail.y - drawH) * 0.5f;

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(ImVec2(offsetX, offsetY), ImVec2(offsetX + drawW, offsetY + drawH),
        IM_COL32(30, 30, 35, 255));

    for (const Window2D& w : windows)
    {
        if (!w.glTexture)
            continue;
        const float sx = offsetX + (w.x - frameMinX) * scale;
        const float sy = offsetY + (w.y - frameMinY) * scale;
        const float sw = w.width * scale;
        const float sh = w.height * scale;

        float uvs[8] = {w.uv[0], w.uv[1], w.uv[2], w.uv[3], w.uv[4], w.uv[5], w.uv[6], w.uv[7]};
        float uvMin = uvs[0], uvMax = uvs[0];
        for (int i = 1; i < 8; ++i)
        {
            uvMin = std::min(uvMin, uvs[i]);
            uvMax = std::max(uvMax, uvs[i]);
        }
        if (uvMax > 1.5f && w.textureWidth > 0 && w.textureHeight > 0)
        {
            for (int i = 0; i < 4; ++i)
            {
                uvs[i * 2] /= float(w.textureWidth);
                uvs[i * 2 + 1] /= float(w.textureHeight);
            }
        }

        const ImVec2 uv0(uvs[0], uvs[1]);
        const ImVec2 uv1(uvs[2], uvs[3]);
        const ImVec2 uv2(uvs[4], uvs[5]);
        const ImVec2 uv3(uvs[6], uvs[7]);

        ImVec2 p0(sx, sy);
        ImVec2 p1(sx + sw, sy);
        ImVec2 p2(sx + sw, sy + sh);
        ImVec2 p3(sx, sy + sh);

        if (std::abs(w.rotation) > 0.0001f)
        {
            const float cx = sx + w.pivotX * scale;
            const float cy = sy + w.pivotY * scale;
            const float rad = w.rotation;
            const float c = std::cos(rad);
            const float s = std::sin(rad);
            auto rot = [&](ImVec2 p) {
                const float dx = p.x - cx;
                const float dy = p.y - cy;
                return ImVec2(cx + dx * c - dy * s, cy + dx * s + dy * c);
                };
            p0 = rot(p0);
            p1 = rot(p1);
            p2 = rot(p2);
            p3 = rot(p3);
        }

        drawList->AddImageQuad(static_cast<ImTextureID>(intptr_t(w.glTexture)), p0, p1, p2, p3, uv0, uv1, uv2, uv3);
    }

    ImGui::Dummy(ImVec2(avail.x, avail.y));
}

void HudPreview::DrawFields() const
{
    if (!active)
        return;
    if (!error.empty())
        FieldRow("error", error);
    FieldRow("windows", std::to_string(windows.size()));
    for (size_t i = 0; i < windows.size(); ++i)
    {
        const Window2D& w = windows[i];
        FieldRow(("w" + std::to_string(i) + ".pos").c_str(),
            std::to_string(w.x) + ", " + std::to_string(w.y));
        FieldRow(("w" + std::to_string(i) + ".size").c_str(),
            std::to_string(w.width) + " x " + std::to_string(w.height));
        FieldRow(("w" + std::to_string(i) + ".texture").c_str(),
            w.textureName.empty() ? HexString(w.textureCRC) : w.textureName);
        if (w.glTexture)
            FieldRow(("w" + std::to_string(i) + ".texSize").c_str(),
                std::to_string(w.textureWidth) + " x " + std::to_string(w.textureHeight));
    }
}