#include "animation/glb_animation.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{

struct JsonValue
{
    enum Type
    {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object
    } type = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<JsonValue> a;
    std::vector<std::pair<std::string, JsonValue>> o;

    const JsonValue* Get(const char* key) const
    {
        if (type != Object)
            return nullptr;
        for (const auto& kv : o)
            if (kv.first == key)
                return &kv.second;
        return nullptr;
    }
    double Num(const char* key, double fallback = 0) const
    {
        const auto* v = Get(key);
        return v && v->type == Number ? v->n : fallback;
    }
    const std::string& Str(const char* key) const
    {
        static const std::string empty;
        const auto* v = Get(key);
        return v && v->type == String ? v->s : empty;
    }
    const JsonValue& At(size_t i) const
    {
        static const JsonValue none;
        return type == Array && i < a.size() ? a[i] : none;
    }
    size_t Size() const { return type == Array ? a.size() : type == Object ? o.size() : 0; }
};

struct ParseCursor
{
    const char* p;
    const char* end;
};

void SkipWs(ParseCursor& c)
{
    while (c.p < c.end && (*c.p == ' ' || *c.p == '\t' || *c.p == '\n' || *c.p == '\r'))
        ++c.p;
}

JsonValue ParseValue(ParseCursor& c);

JsonValue ParseString(ParseCursor& c)
{
    if (c.p >= c.end || *c.p != '"')
        throw std::runtime_error("GLB JSON string expected.");
    ++c.p;
    JsonValue v;
    v.type = JsonValue::String;
    while (c.p < c.end && *c.p != '"')
    {
        if (*c.p == '\\' && c.p + 1 < c.end)
        {
            ++c.p;
            switch (*c.p)
            {
            case '"':
            case '\\':
            case '/':
                v.s.push_back(*c.p);
                break;
            case 'b':
                v.s.push_back('\b');
                break;
            case 'f':
                v.s.push_back('\f');
                break;
            case 'n':
                v.s.push_back('\n');
                break;
            case 'r':
                v.s.push_back('\r');
                break;
            case 't':
                v.s.push_back('\t');
                break;
            case 'u':
                if (c.p + 4 >= c.end)
                    throw std::runtime_error("GLB JSON bad unicode escape.");
                c.p += 4;
                v.s.push_back('?');
                break;
            default:
                v.s.push_back(*c.p);
                break;
            }
            ++c.p;
            continue;
        }
        v.s.push_back(*c.p++);
    }
    if (c.p >= c.end)
        throw std::runtime_error("GLB JSON unterminated string.");
    ++c.p;
    return v;
}

JsonValue ParseNumber(ParseCursor& c)
{
    const char* start = c.p;
    if (c.p < c.end && *c.p == '-')
        ++c.p;
    while (c.p < c.end && *c.p >= '0' && *c.p <= '9')
        ++c.p;
    if (c.p < c.end && *c.p == '.')
    {
        ++c.p;
        while (c.p < c.end && *c.p >= '0' && *c.p <= '9')
            ++c.p;
    }
    if (c.p < c.end && (*c.p == 'e' || *c.p == 'E'))
    {
        ++c.p;
        if (c.p < c.end && (*c.p == '+' || *c.p == '-'))
            ++c.p;
        while (c.p < c.end && *c.p >= '0' && *c.p <= '9')
            ++c.p;
    }
    JsonValue v;
    v.type = JsonValue::Number;
    v.n = std::strtod(start, nullptr);
    return v;
}

JsonValue ParseArray(ParseCursor& c)
{
    if (c.p >= c.end || *c.p != '[')
        throw std::runtime_error("GLB JSON array expected.");
    ++c.p;
    JsonValue v;
    v.type = JsonValue::Array;
    SkipWs(c);
    if (c.p < c.end && *c.p == ']')
    {
        ++c.p;
        return v;
    }
    while (c.p < c.end)
    {
        v.a.push_back(ParseValue(c));
        SkipWs(c);
        if (c.p < c.end && *c.p == ']')
        {
            ++c.p;
            return v;
        }
        if (c.p >= c.end || *c.p != ',')
            throw std::runtime_error("GLB JSON array comma expected.");
        ++c.p;
        SkipWs(c);
    }
    throw std::runtime_error("GLB JSON unterminated array.");
}

JsonValue ParseObject(ParseCursor& c)
{
    if (c.p >= c.end || *c.p != '{')
        throw std::runtime_error("GLB JSON object expected.");
    ++c.p;
    JsonValue v;
    v.type = JsonValue::Object;
    SkipWs(c);
    if (c.p < c.end && *c.p == '}')
    {
        ++c.p;
        return v;
    }
    while (c.p < c.end)
    {
        SkipWs(c);
        auto key = ParseString(c);
        SkipWs(c);
        if (c.p >= c.end || *c.p != ':')
            throw std::runtime_error("GLB JSON colon expected.");
        ++c.p;
        v.o.emplace_back(std::move(key.s), ParseValue(c));
        SkipWs(c);
        if (c.p < c.end && *c.p == '}')
        {
            ++c.p;
            return v;
        }
        if (c.p >= c.end || *c.p != ',')
            throw std::runtime_error("GLB JSON object comma expected.");
        ++c.p;
    }
    throw std::runtime_error("GLB JSON unterminated object.");
}

JsonValue ParseValue(ParseCursor& c)
{
    SkipWs(c);
    if (c.p >= c.end)
        throw std::runtime_error("GLB JSON unexpected end.");
    if (*c.p == '"')
        return ParseString(c);
    if (*c.p == '{')
        return ParseObject(c);
    if (*c.p == '[')
        return ParseArray(c);
    if (*c.p == 't' && c.end - c.p >= 4 && std::memcmp(c.p, "true", 4) == 0)
    {
        c.p += 4;
        JsonValue v;
        v.type = JsonValue::Bool;
        v.b = true;
        return v;
    }
    if (*c.p == 'f' && c.end - c.p >= 5 && std::memcmp(c.p, "false", 5) == 0)
    {
        c.p += 5;
        JsonValue v;
        v.type = JsonValue::Bool;
        v.b = false;
        return v;
    }
    if (*c.p == 'n' && c.end - c.p >= 4 && std::memcmp(c.p, "null", 4) == 0)
    {
        c.p += 4;
        return JsonValue{};
    }
    if (*c.p == '-' || (*c.p >= '0' && *c.p <= '9'))
        return ParseNumber(c);
    throw std::runtime_error("GLB JSON unexpected token.");
}

struct GlbFile
{
    JsonValue root;
    std::vector<uint8_t> bin;
};

GlbFile ReadGlb(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::runtime_error("Could not open GLB file.");
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (data.size() < 12)
        throw std::runtime_error("GLB file is too small.");
    uint32_t magic = 0, version = 0, length = 0;
    std::memcpy(&magic, data.data(), 4);
    std::memcpy(&version, data.data() + 4, 4);
    std::memcpy(&length, data.data() + 8, 4);
    if (magic != 0x46546C67u)
        throw std::runtime_error("Not a GLB file (missing glTF magic).");
    if (version != 2)
        throw std::runtime_error("Only glTF 2.0 GLB is supported.");
    if (length > data.size())
        throw std::runtime_error("GLB length exceeds file size.");

    GlbFile file;
    size_t offset = 12;
    while (offset + 8 <= data.size())
    {
        uint32_t chunkLength = 0, chunkType = 0;
        std::memcpy(&chunkLength, data.data() + offset, 4);
        std::memcpy(&chunkType, data.data() + offset + 4, 4);
        offset += 8;
        if (offset + chunkLength > data.size())
            throw std::runtime_error("GLB chunk exceeds file size.");
        if (chunkType == 0x4E4F534Au)
        {
            ParseCursor cursor{reinterpret_cast<const char*>(data.data() + offset),
                               reinterpret_cast<const char*>(data.data() + offset + chunkLength)};
            file.root = ParseValue(cursor);
        }
        else if (chunkType == 0x004E4942u)
        {
            file.bin.assign(data.begin() + static_cast<std::ptrdiff_t>(offset),
                            data.begin() + static_cast<std::ptrdiff_t>(offset + chunkLength));
        }
        offset += chunkLength;
    }
    if (file.root.type != JsonValue::Object)
        throw std::runtime_error("GLB JSON chunk missing.");
    return file;
}

const uint8_t* AccessorBytes(const GlbFile& file, int accessorIndex, size_t& count, int& componentType,
                             int& typeComponents)
{
    const auto* accessors = file.root.Get("accessors");
    if (!accessors || accessors->type != JsonValue::Array || accessorIndex < 0 ||
        size_t(accessorIndex) >= accessors->Size())
        throw std::runtime_error("GLB accessor missing.");
    const auto& acc = accessors->At(size_t(accessorIndex));
    count = size_t(acc.Num("count"));
    componentType = int(acc.Num("componentType"));
    const std::string& type = acc.Str("type");
    if (type == "SCALAR")
        typeComponents = 1;
    else if (type == "VEC2")
        typeComponents = 2;
    else if (type == "VEC3")
        typeComponents = 3;
    else if (type == "VEC4")
        typeComponents = 4;
    else if (type == "MAT4")
        typeComponents = 16;
    else
        throw std::runtime_error("GLB unsupported accessor type.");
    const int bufferViewIndex = int(acc.Num("bufferView", -1));
    if (bufferViewIndex < 0)
        throw std::runtime_error("GLB accessor has no bufferView.");
    const auto* views = file.root.Get("bufferViews");
    if (!views || views->type != JsonValue::Array || size_t(bufferViewIndex) >= views->Size())
        throw std::runtime_error("GLB bufferView missing.");
    const auto& view = views->At(size_t(bufferViewIndex));
    const size_t byteOffset = size_t(view.Num("byteOffset")) + size_t(acc.Num("byteOffset"));
    const size_t componentBytes = componentType == 5126   ? 4
                                  : componentType == 5123 ? 2
                                  : componentType == 5121 ? 1
                                  : componentType == 5125 ? 4
                                                          : 0;
    if (!componentBytes)
        throw std::runtime_error("GLB unsupported component type.");
    const size_t needed = byteOffset + count * size_t(typeComponents) * componentBytes;
    if (needed > file.bin.size())
        throw std::runtime_error("GLB accessor data exceeds BIN chunk.");
    return file.bin.data() + byteOffset;
}

void ReadFloats(const GlbFile& file, int accessorIndex, std::vector<float>& out)
{
    size_t count = 0;
    int componentType = 0, comps = 0;
    const uint8_t* bytes = AccessorBytes(file, accessorIndex, count, componentType, comps);
    out.resize(count * size_t(comps));
    if (componentType == 5126)
        std::memcpy(out.data(), bytes, out.size() * sizeof(float));
    else
        throw std::runtime_error("GLB animation accessors must be float.");
}

BUMatrix ComposeTRS(const float t[3], const float q[4], const float s[3])
{
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float x2 = x + x, y2 = y + y, z2 = z + z;
    const float xx = x * x2, xy = x * y2, xz = x * z2;
    const float yy = y * y2, yz = y * z2, zz = z * z2;
    const float wx = w * x2, wy = w * y2, wz = w * z2;
    BUMatrix m{};
    m.m[0][0] = (1.f - (yy + zz)) * s[0];
    m.m[0][1] = (xy + wz) * s[0];
    m.m[0][2] = (xz - wy) * s[0];
    m.m[0][3] = 0.f;
    m.m[1][0] = (xy - wz) * s[1];
    m.m[1][1] = (1.f - (xx + zz)) * s[1];
    m.m[1][2] = (yz + wx) * s[1];
    m.m[1][3] = 0.f;
    m.m[2][0] = (xz + wy) * s[2];
    m.m[2][1] = (yz - wx) * s[2];
    m.m[2][2] = (1.f - (xx + yy)) * s[2];
    m.m[2][3] = 0.f;
    m.m[3][0] = t[0];
    m.m[3][1] = t[1];
    m.m[3][2] = t[2];
    m.m[3][3] = 1.f;
    return m;
}

float Lerp(float a, float b, float t) { return a + (b - a) * t; }

void SampleVec3(const std::vector<GlbAnimation::Vec3Key>& keys, float time, float out[3])
{
    if (keys.empty())
    {
        out[0] = out[1] = out[2] = 0.f;
        return;
    }
    if (time <= keys.front().time || keys.size() == 1)
    {
        out[0] = keys.front().v[0];
        out[1] = keys.front().v[1];
        out[2] = keys.front().v[2];
        return;
    }
    if (time >= keys.back().time)
    {
        out[0] = keys.back().v[0];
        out[1] = keys.back().v[1];
        out[2] = keys.back().v[2];
        return;
    }
    size_t i = 1;
    while (i < keys.size() && keys[i].time < time)
        ++i;
    const auto& a = keys[i - 1];
    const auto& b = keys[i];
    const float u = (time - a.time) / std::max(1e-8f, b.time - a.time);
    out[0] = Lerp(a.v[0], b.v[0], u);
    out[1] = Lerp(a.v[1], b.v[1], u);
    out[2] = Lerp(a.v[2], b.v[2], u);
}

void NlerpQuat(const float a[4], const float b[4], float u, float out[4])
{
    float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    float bx = b[0], by = b[1], bz = b[2], bw = b[3];
    if (dot < 0.f)
    {
        bx = -bx;
        by = -by;
        bz = -bz;
        bw = -bw;
        dot = -dot;
    }
    out[0] = Lerp(a[0], bx, u);
    out[1] = Lerp(a[1], by, u);
    out[2] = Lerp(a[2], bz, u);
    out[3] = Lerp(a[3], bw, u);
    const float len = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
    if (len > 1e-8f)
    {
        out[0] /= len;
        out[1] /= len;
        out[2] /= len;
        out[3] /= len;
    }
}

void SampleQuat(const std::vector<GlbAnimation::QuatKey>& keys, float time, float out[4])
{
    if (keys.empty())
    {
        out[0] = out[1] = out[2] = 0.f;
        out[3] = 1.f;
        return;
    }
    if (time <= keys.front().time || keys.size() == 1)
    {
        out[0] = keys.front().q[0];
        out[1] = keys.front().q[1];
        out[2] = keys.front().q[2];
        out[3] = keys.front().q[3];
        return;
    }
    if (time >= keys.back().time)
    {
        out[0] = keys.back().q[0];
        out[1] = keys.back().q[1];
        out[2] = keys.back().q[2];
        out[3] = keys.back().q[3];
        return;
    }
    size_t i = 1;
    while (i < keys.size() && keys[i].time < time)
        ++i;
    const auto& a = keys[i - 1];
    const auto& b = keys[i];
    const float u = (time - a.time) / std::max(1e-8f, b.time - a.time);
    NlerpQuat(a.q, b.q, u, out);
}

std::string NormalizeBoneName(std::string name)
{
    for (char& c : name)
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    return name;
}

} // namespace

void DecomposeTRS(const BUMatrix& m, float t[3], float q[4], float s[3])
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

std::vector<BUMatrix> GlbAnimation::SampleLocal(const RZHierarchy& skeleton, float time) const
{
    std::vector<BUMatrix> local(skeleton.bones.size());
    for (size_t i = 0; i < skeleton.bones.size(); ++i)
        local[i] = skeleton.bones[i].bind.Matrix();
    const float t = std::clamp(time, 0.f, duration);
    for (size_t bone = 0; bone < tracks.size() && bone < skeleton.bones.size(); ++bone)
    {
        const auto& track = tracks[bone];
        if (track.translation.empty() && track.rotation.empty() && track.scale.empty())
            continue;
        float tr[3] = {0, 0, 0}, q[4] = {0, 0, 0, 1}, sc[3] = {1, 1, 1};
        if (!track.translation.empty())
            SampleVec3(track.translation, t, tr);
        else
        {
            const auto m = skeleton.bones[bone].bind.Matrix();
            tr[0] = m.m[3][0];
            tr[1] = m.m[3][1];
            tr[2] = m.m[3][2];
        }
        if (!track.rotation.empty())
            SampleQuat(track.rotation, t, q);
        if (!track.scale.empty())
            SampleVec3(track.scale, t, sc);
        local[bone] = ComposeTRS(tr, q, sc);
    }
    return local;
}

GlbAnimation LoadGlbAnimation(const std::string& path, const RZHierarchy& skeleton)
{
    const GlbFile file = ReadGlb(path);
    const auto* nodes = file.root.Get("nodes");
    const auto* animations = file.root.Get("animations");
    if (!nodes || nodes->type != JsonValue::Array)
        throw std::runtime_error("GLB has no nodes.");
    if (!animations || animations->type != JsonValue::Array || animations->Size() == 0)
        throw std::runtime_error("GLB has no animations.");

    std::unordered_map<std::string, int> nodeByName;
    for (size_t i = 0; i < nodes->Size(); ++i)
    {
        const auto& node = nodes->At(i);
        const std::string& name = node.Str("name");
        if (!name.empty())
            nodeByName[NormalizeBoneName(name)] = int(i);
    }

    GlbAnimation out;
    out.tracks.resize(skeleton.bones.size());
    out.boneToNode.assign(skeleton.bones.size(), -1);
    size_t mapped = 0;
    for (size_t i = 0; i < skeleton.bones.size(); ++i)
    {
        const auto it = nodeByName.find(NormalizeBoneName(skeleton.bones[i].name));
        if (it != nodeByName.end())
        {
            out.boneToNode[i] = it->second;
            ++mapped;
        }
    }
    if (mapped == 0)
        throw std::runtime_error("GLB skeleton does not match: no bone names in common.");

    const auto& anim = animations->At(0);
    out.name = anim.Str("name");
    if (out.name.empty())
        out.name = "GLB animation";
    const auto* channels = anim.Get("channels");
    const auto* samplers = anim.Get("samplers");
    if (!channels || !samplers || channels->type != JsonValue::Array || samplers->type != JsonValue::Array)
        throw std::runtime_error("GLB animation has no channels.");

    std::unordered_map<int, size_t> nodeToBone;
    for (size_t i = 0; i < out.boneToNode.size(); ++i)
        if (out.boneToNode[i] >= 0)
            nodeToBone[out.boneToNode[i]] = i;

    float maxTime = 0.f;
    for (size_t ci = 0; ci < channels->Size(); ++ci)
    {
        const auto& channel = channels->At(ci);
        const int samplerIndex = int(channel.Num("sampler", -1));
        const auto* target = channel.Get("target");
        if (!target || samplerIndex < 0 || size_t(samplerIndex) >= samplers->Size())
            continue;
        const int nodeIndex = int(target->Num("node", -1));
        const std::string& pathTarget = target->Str("path");
        const auto boneIt = nodeToBone.find(nodeIndex);
        if (boneIt == nodeToBone.end())
            continue;
        const size_t bone = boneIt->second;
        const auto& sampler = samplers->At(size_t(samplerIndex));
        const int input = int(sampler.Num("input", -1));
        const int output = int(sampler.Num("output", -1));
        if (input < 0 || output < 0)
            continue;
        std::vector<float> times, values;
        ReadFloats(file, input, times);
        ReadFloats(file, output, values);
        if (times.empty())
            continue;
        maxTime = std::max(maxTime, times.back());
        if (pathTarget == "translation")
        {
            auto& keys = out.tracks[bone].translation;
            keys.resize(times.size());
            for (size_t k = 0; k < times.size(); ++k)
            {
                keys[k].time = times[k];
                if (k * 3 + 2 < values.size())
                {
                    keys[k].v[0] = values[k * 3 + 0];
                    keys[k].v[1] = values[k * 3 + 1];
                    keys[k].v[2] = values[k * 3 + 2];
                }
            }
        }
        else if (pathTarget == "rotation")
        {
            auto& keys = out.tracks[bone].rotation;
            keys.resize(times.size());
            for (size_t k = 0; k < times.size(); ++k)
            {
                keys[k].time = times[k];
                if (k * 4 + 3 < values.size())
                {
                    keys[k].q[0] = values[k * 4 + 0];
                    keys[k].q[1] = values[k * 4 + 1];
                    keys[k].q[2] = values[k * 4 + 2];
                    keys[k].q[3] = values[k * 4 + 3];
                }
            }
        }
        else if (pathTarget == "scale")
        {
            auto& keys = out.tracks[bone].scale;
            keys.resize(times.size());
            for (size_t k = 0; k < times.size(); ++k)
            {
                keys[k].time = times[k];
                if (k * 3 + 2 < values.size())
                {
                    keys[k].v[0] = values[k * 3 + 0];
                    keys[k].v[1] = values[k * 3 + 1];
                    keys[k].v[2] = values[k * 3 + 2];
                }
            }
        }
    }
    out.duration = maxTime;
    if (out.duration <= 0.f)
        throw std::runtime_error("GLB animation has no keyframes for matching bones.");
    return out;
}
