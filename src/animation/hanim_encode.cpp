#include "animation/hanim_encode.h"
#include "package/package_layout.h"
#include "Resource/ResourceHeader.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <vector>

namespace
{

void WriteU8(std::vector<uint8_t>& out, uint8_t v) { out.push_back(v); }

void WriteU16(std::vector<uint8_t>& out, uint16_t v, bool little)
{
    if (little)
    {
        out.push_back(uint8_t(v));
        out.push_back(uint8_t(v >> 8));
    }
    else
    {
        out.push_back(uint8_t(v >> 8));
        out.push_back(uint8_t(v));
    }
}

void WriteU32(std::vector<uint8_t>& out, uint32_t v, bool little)
{
    if (little)
    {
        out.push_back(uint8_t(v));
        out.push_back(uint8_t(v >> 8));
        out.push_back(uint8_t(v >> 16));
        out.push_back(uint8_t(v >> 24));
    }
    else
    {
        out.push_back(uint8_t(v >> 24));
        out.push_back(uint8_t(v >> 16));
        out.push_back(uint8_t(v >> 8));
        out.push_back(uint8_t(v));
    }
}

void WriteF32(std::vector<uint8_t>& out, float v, bool little)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &v, 4);
    WriteU32(out, bits, little);
}

void Align(std::vector<uint8_t>& out, size_t n)
{
    while (out.size() % n)
        out.push_back(0);
}

void WriteI16(std::vector<uint8_t>& out, int16_t v, bool little)
{
    WriteU16(out, uint16_t(v), little);
}

void WriteQuat(std::vector<uint8_t>& out, const float q[4], bool little)
{
    Align(out, 2);
    for (int i = 0; i < 4; ++i)
    {
        float c = std::clamp(q[i], -1.f, 1.f);
        WriteI16(out, int16_t(std::lround(c * 32767.f)), little);
    }
}

void WriteTrackKeys(std::vector<uint8_t>& out, uint8_t index, const float t[3], const float q[4],
                    const float s[3], bool little)
{
    WriteU8(out, 0);
    WriteU8(out, index);
    Align(out, 2);
    WriteU16(out, uint16_t(1 | 16 | 512), little);
    Align(out, 4);
    for (int i = 0; i < 3; ++i)
        WriteF32(out, s[i], little);
    Align(out, 4);
    for (int i = 0; i < 3; ++i)
        WriteF32(out, t[i], little);
    WriteQuat(out, q, little);
}

void DecomposeLocal(const BUMatrix& m, float t[3], float q[4], float s[3])
{
    t[0] = m.m[3][0];
    t[1] = m.m[3][1];
    t[2] = m.m[3][2];
    s[0] = std::sqrt(m.m[0][0] * m.m[0][0] + m.m[0][1] * m.m[0][1] + m.m[0][2] * m.m[0][2]);
    s[1] = std::sqrt(m.m[1][0] * m.m[1][0] + m.m[1][1] * m.m[1][1] + m.m[1][2] * m.m[1][2]);
    s[2] = std::sqrt(m.m[2][0] * m.m[2][0] + m.m[2][1] * m.m[2][1] + m.m[2][2] * m.m[2][2]);
    const float det = m.m[0][0] * (m.m[1][1] * m.m[2][2] - m.m[1][2] * m.m[2][1]) -
                      m.m[0][1] * (m.m[1][0] * m.m[2][2] - m.m[1][2] * m.m[2][0]) +
                      m.m[0][2] * (m.m[1][0] * m.m[2][1] - m.m[1][1] * m.m[2][0]);
    if (det < 0.f)
        s[0] = -s[0];
    for (int k = 0; k < 3; ++k)
        if (std::fabs(s[k]) < 1e-8f)
            s[k] = 1.f;
    const float r00 = m.m[0][0] / s[0], r01 = m.m[1][0] / s[1], r02 = m.m[2][0] / s[2];
    const float r10 = m.m[0][1] / s[0], r11 = m.m[1][1] / s[1], r12 = m.m[2][1] / s[2];
    const float r20 = m.m[0][2] / s[0], r21 = m.m[1][2] / s[1], r22 = m.m[2][2] / s[2];
    const float tr = r00 + r11 + r22;
    if (tr > 0.f)
    {
        const float n = std::sqrt(tr + 1.f) * 2.f;
        q[3] = 0.25f * n;
        q[0] = (r21 - r12) / n;
        q[1] = (r02 - r20) / n;
        q[2] = (r10 - r01) / n;
    }
    else if (r00 > r11 && r00 > r22)
    {
        const float n = std::sqrt(1.f + r00 - r11 - r22) * 2.f;
        q[3] = (r21 - r12) / n;
        q[0] = 0.25f * n;
        q[1] = (r01 + r10) / n;
        q[2] = (r02 + r20) / n;
    }
    else if (r11 > r22)
    {
        const float n = std::sqrt(1.f + r11 - r00 - r22) * 2.f;
        q[3] = (r02 - r20) / n;
        q[0] = (r01 + r10) / n;
        q[1] = 0.25f * n;
        q[2] = (r12 + r21) / n;
    }
    else
    {
        const float n = std::sqrt(1.f + r22 - r00 - r11) * 2.f;
        q[3] = (r10 - r01) / n;
        q[0] = (r02 + r20) / n;
        q[1] = (r12 + r21) / n;
        q[2] = 0.25f * n;
    }
}

void PutF32(std::vector<uint8_t>& data, size_t at, float value, bool little)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &value, 4);
    for (size_t i = 0; i < 4; ++i)
        data.at(at + i) = uint8_t(bits >> (little ? 8 * i : 24 - 8 * i));
}

CMChunk* FindMutable(CMChunk& chunk, uint32_t id)
{
    if (chunk.GetMaskedID() == id)
        return &chunk;
    for (auto& child : chunk.children)
        if (auto* found = FindMutable(child, id))
            return found;
    return nullptr;
}

std::vector<uint8_t> EncodeKeyframes(const RZHAnim& base, const RZHierarchy& skeleton,
                                     const GlbImportedAnimation& glb, float sampleHz, bool little)
{
    const float duration = std::max(glb.duration, 1.f / sampleHz);
    const float interval = 1.f / sampleHz;
    const int frameCount = std::max(1, int(std::ceil(duration * sampleHz)) + 1);

    std::vector<int> trackToBone(base.tracks.size(), -1);
    for (size_t t = 0; t < base.tracks.size(); ++t)
    {
        for (size_t b = 0; b < skeleton.bones.size(); ++b)
            if (skeleton.bones[b].crc == base.tracks[t].boneCRC)
            {
                trackToBone[t] = int(b);
                break;
            }
    }

    std::vector<uint8_t> out;
    out.reserve(size_t(frameCount) * base.tracks.size() * 48 + 64);

    for (int f = 0; f < frameCount; ++f)
    {
        const float time = std::min(duration, float(f) * interval);
        auto local = glb.SampleLocal(skeleton, time);

        std::vector<uint8_t> payload;
        uint16_t written = 0;
        for (size_t t = 0; t < base.tracks.size(); ++t)
        {
            const int bone = trackToBone[t];
            if (bone < 0 || bone >= int(local.size()))
                continue;
            if (glb.tracks.empty() || size_t(bone) >= glb.tracks.size())
                continue;
            const auto& track = glb.tracks[size_t(bone)];
            if (track.translation.empty() && track.rotation.empty() && track.scale.empty())
                continue;
            float tr[3], q[4], sc[3];
            DecomposeLocal(local[size_t(bone)], tr, q, sc);
            WriteTrackKeys(payload, uint8_t(t), tr, q, sc, little);
            ++written;
        }
        Align(payload, 4);

        const size_t frameStart = out.size();
        WriteF32(out, time, little);
        WriteU16(out, written, little);
        WriteU8(out, 0);
        WriteU8(out, 0);
        WriteU32(out, uint32_t(payload.size()), little);
        out.insert(out.end(), payload.begin(), payload.end());
        if (out.size() <= frameStart)
            throw std::runtime_error("Failed to encode animation frame.");
    }

    WriteF32(out, duration, little);
    WriteU16(out, 0, little);
    WriteU8(out, 0);
    WriteU8(out, 255);
    WriteU32(out, 0, little);
    return out;
}

} // namespace

void ReplaceHAnimFromGlb(PackageSession& session, const CMChunk& resourceChunk, const RZHierarchy& skeleton,
                         const GlbImportedAnimation& glb, float sampleHz)
{
    if (!session.package)
        throw std::runtime_error("No package is open.");
    auto& package = *session.package;
    const auto* headerChunk = resourceChunk.FindChild(GenSub_ResourceHeader);
    if (!headerChunk)
        throw std::runtime_error("Animation resource header is missing.");
    CMChunkResourceHeader header(*headerChunk);
    if (header.GetResourceType() != kCMResourceType_HAnim)
        throw std::runtime_error("Selected resource is not an animation.");

    auto clip = RZHAnim::Load(package, resourceChunk, RZHAnim::LoadMode::Metadata);
    if (clip.tracks.empty())
        throw std::runtime_error("Animation has no bone tracks to replace.");

    auto* post = const_cast<CMChunk*>(package.FindRootAtOffset(header.GetDataOffset()));
    if (!post)
        throw std::runtime_error("Animation post-load data is missing.");

    std::vector<CMChunk*> buffers;
    std::function<void(CMChunk&)> collect = [&](CMChunk& c) {
        if (c.GetMaskedID() == HAnim_Resource && c.version == 5)
            buffers.push_back(&c);
        for (auto& child : c.children)
            collect(child);
    };
    collect(*post);
    if (buffers.empty())
        throw std::runtime_error("Animation has no v5 keyframe buffers to replace.");

    const bool little = package.isLittleEndian;
    auto encoded = EncodeKeyframes(clip, skeleton, glb, sampleHz, little);
    const float duration = std::max(glb.duration, 1.f / sampleHz);

    auto* infoLib = FindMutable(const_cast<CMChunk&>(resourceChunk), HAnim_Info);
    auto* infoPost = FindMutable(*post, HAnim_Info);
    auto updateInfo = [&](CMChunk* info) {
        if (!info || info->data.size() < 12)
            return;
        PutF32(info->data, 4, duration, little);
        PutF32(info->data, 8, 1.f / sampleHz, little);
    };
    updateInfo(infoLib);
    updateInfo(infoPost);

    std::vector<std::vector<uint8_t>> previous;
    previous.reserve(buffers.size());
    for (CMChunk* buffer : buffers)
        previous.push_back(buffer->data);

    buffers.front()->data.swap(encoded);
    for (size_t i = 1; i < buffers.size(); ++i)
        buffers[i]->data.clear();

    try
    {
        RelayoutPackage(package);
    }
    catch (...)
    {
        for (size_t i = 0; i < buffers.size(); ++i)
            buffers[i]->data.swap(previous[i]);
        throw;
    }

    session.MarkEdited("Animation \"" + clip.name + "\" replaced from GLB. Save the package to write to disk.",
                       header);
}
