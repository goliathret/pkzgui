#include "scene/scene_preview.h"
#include "render/gl.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>

namespace
{
constexpr uint32_t kAdditiveBlend = 0x20;

void SetAdditiveBlend(const ImDrawList*, const ImDrawCmd*)
{
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
}

ImU32 Color(const std::array<float, 4>& rgba)
{
    return ImGui::ColorConvertFloat4ToU32({rgba[0], rgba[1], rgba[2], rgba[3]});
}

void RibbonSegment(ImDrawList& draw, ImTextureID texture, const ImVec2& a, const ImVec2& b, float halfWidth,
                   float from, float to, ImU32 left, ImU32 right)
{
    draw.PushTexture(texture ? ImTextureRef(texture) : ImGui::GetIO().Fonts->TexRef);
    const ImVec2 white = ImGui::GetFontTexUvWhitePixel();
    draw.PrimReserve(6, 4);
    draw.PrimWriteIdx(ImDrawIdx(draw._VtxCurrentIdx));
    draw.PrimWriteIdx(ImDrawIdx(draw._VtxCurrentIdx + 1));
    draw.PrimWriteIdx(ImDrawIdx(draw._VtxCurrentIdx + 2));
    draw.PrimWriteIdx(ImDrawIdx(draw._VtxCurrentIdx));
    draw.PrimWriteIdx(ImDrawIdx(draw._VtxCurrentIdx + 2));
    draw.PrimWriteIdx(ImDrawIdx(draw._VtxCurrentIdx + 3));
    draw.PrimWriteVtx({a.x, a.y - halfWidth}, texture ? ImVec2(from, 0) : white, left);
    draw.PrimWriteVtx({b.x, b.y - halfWidth}, texture ? ImVec2(to, 0) : white, right);
    draw.PrimWriteVtx({b.x, b.y + halfWidth}, texture ? ImVec2(to, 1) : white, right);
    draw.PrimWriteVtx({a.x, a.y + halfWidth}, texture ? ImVec2(from, 1) : white, left);
    draw.PopTexture();
}
}

void ScenePreview::DrawEffect()
{
    if (!particle && !trail)
        return;
    const float duration = std::max(.001f, particle ? std::max(particle->lifetime[0], particle->lifetime[1]) : trail->lifetime);
    if (ImGui::Button(playing ? "Pause effect" : "Play effect"))
        playing = !playing;
    ImGui::SameLine();
    ImGui::TextDisabled("%s", particle ? "Particle sprite" : "Trail ribbon");
    if (trail)
    {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
        ImGui::Combo("##trail layer", &trailLayer, "Layer 1\0Layer 2\0Layer 3\0Layer 4\0");
    }
    if (playing)
        time = std::fmod(time + ImGui::GetIO().DeltaTime, duration);
    DrawTimeline(duration);
    if (textureName.empty())
        ImGui::TextDisabled("Texture is in another package. Add its dependency to preview the image.");
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size = ImGui::GetContentRegionAvail();
    if (size.x < 16 || size.y < 16)
        return;
    ImGui::Dummy(size);
    auto& draw = *ImGui::GetWindowDrawList();
    const ImVec2 end{origin.x + size.x, origin.y + size.y};
    draw.AddRectFilled(origin, end, ImGui::GetColorU32(ImGuiCol_FrameBg));
    draw.PushClipRect(origin, end, true);
    const auto resetRenderState = ImGui::GetPlatformIO().DrawCallback_ResetRenderState;
    const bool additive = resetRenderState && ((particle ? particle->flags : trail->flags) & kAdditiveBlend) != 0;
    if (additive)
        draw.AddCallback(SetAdditiveBlend, nullptr);
    if (particle)
        DrawParticle(origin, size);
    else
        DrawTrail(origin, size);
    if (additive)
        draw.AddCallback(resetRenderState, nullptr);
    draw.PopClipRect();
}

void ScenePreview::DrawParticle(const ImVec2& origin, const ImVec2& size)
{
    const auto& effect = *particle;
    const float lifetime = std::max(.001f, std::max(effect.lifetime[0], effect.lifetime[1]));
    const auto key = effect.Sample(time / lifetime);
    float maxSize = .001f;
    for (const auto& pose : effect.keys)
        maxSize = std::max({maxSize, std::abs(pose.size[0]), std::abs(pose.size[1])});
    const float scale = .38f * std::min(size.x, size.y) / maxSize;
    const float sine = std::sin(key.rotation), cosine = std::cos(key.rotation);
    const ImVec2 center{origin.x + size.x * .5f, origin.y + size.y * .5f};
    const auto corner = [&](float x, float y) {
        x *= scale * key.size[0];
        y *= scale * key.size[1];
        return ImVec2(center.x + x * cosine - y * sine, center.y + x * sine + y * cosine);
    };
    const auto a = corner(-1, -1), b = corner(1, -1), c = corner(1, 1), d = corner(-1, 1);
    auto& draw = *ImGui::GetWindowDrawList();
    if (const auto texture = Texture(effect.textureCRC).id)
    {
        std::array<std::array<float, 2>, 4> uv{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
        if (!effect.frames.empty())
        {
            const float offset = std::fmod(time * std::clamp(effect.framesPerSecond, 0.f, 1000.f), float(effect.frameCount));
            const auto next = std::upper_bound(effect.frames.begin(), effect.frames.end(), uint32_t(offset),
                [](uint32_t index, const RZParticle::Frame& frame) { return index < frame.index; });
            uv = (next == effect.frames.begin() ? *next : *std::prev(next)).uv;
        }
        draw.AddImageQuad(static_cast<ImTextureID>(texture), a, b, c, d, {uv[0][0], uv[0][1]}, {uv[1][0], uv[1][1]},
                          {uv[2][0], uv[2][1]}, {uv[3][0], uv[3][1]}, Color(key.color));
    }
    else
        draw.AddQuadFilled(a, b, c, d, Color(key.color));
}

void ScenePreview::DrawTrail(const ImVec2& origin, const ImVec2& size)
{
    const auto& effect = *trail;
    auto& draw = *ImGui::GetWindowDrawList();
    const auto texture = static_cast<ImTextureID>(Texture(effect.textureCRC).id);
    const float progress = std::clamp(time / std::max(.001f, effect.lifetime), 0.f, 1.f);
    const float width = .095f * std::min(size.x, size.y);
    const int steps = int(std::clamp(effect.subdivisions, 24u, 96u));
    const auto point = [&](float age) {
        return ImVec2(origin.x + size.x * (.88f - .76f * age),
                      origin.y + size.y * (.5f + .16f * std::sin(5.f * (age - progress))));
    };
    for (int i = steps - 1; i >= 0; --i)
    {
        const float age = float(i) / steps, next = float(i + 1) / steps;
        if (age >= progress)
            continue;
        const float end = std::min(next, progress);
        RibbonSegment(draw, texture, point(age), point(end), width, age, end,
                      Color(effect.Sample(size_t(trailLayer), age)), Color(effect.Sample(size_t(trailLayer), end)));
    }
}
