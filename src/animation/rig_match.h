#pragma once
#include "Resource/RZGeometrySkin.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <vector>

inline std::string RigBaseName(const std::string& name)
{
    std::string out;
    int depth = 0;
    for (const char c : name)
    {
        if (c == '[')
            ++depth;
        else if (c == ']')
            depth = std::max(0, depth - 1);
        else if (!depth)
            out += char(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

inline size_t RigPrefixLength(const std::string& rig, const std::string& model)
{
    const std::string base = RigBaseName(rig), target = RigBaseName(model);
    return !base.empty() && base.size() < target.size() && target.compare(0, base.size(), base) == 0 ? base.size()
                                                                                                   : 0;
}

// Mean distance from each skinned vertex to the weighted bind position of the bones that move it. The rig the skin
// was built on keeps its bones inside the mesh; one with another bone order or build leaves them far away.
inline double SkinFitError(const RZGeometrySkin& skin, const RZGeometry& geometry, const RZHierarchy& skeleton)
{
    std::vector<CMTransforms> bind;
    for (const auto& bone : skeleton.bones)
        bind.push_back(bone.bind);
    const auto world = skeleton.WorldPose(bind);
    double total = 0;
    size_t counted = 0;
    for (size_t m = 0; m < geometry.meshes.size() && m < skin.meshes.size(); ++m)
    {
        const auto& mesh = geometry.meshes[m];
        for (size_t v = 0; v < mesh.VertexCount() && v < skin.meshes[m].size(); ++v)
        {
            const auto& influence = skin.meshes[m][v];
            double position[3] = {}, weight = 0;
            for (size_t i = 0; i < 4; ++i)
            {
                if (!(influence.weights[i] > 0) || influence.bones[i] >= world.size())
                    continue;
                for (int axis = 0; axis < 3; ++axis)
                    position[axis] += influence.weights[i] * world[influence.bones[i]].m[3][axis];
                weight += influence.weights[i];
            }
            if (weight <= 0)
                continue;
            double distance = 0;
            for (int axis = 0; axis < 3; ++axis)
            {
                const double offset = position[axis] / weight - mesh.positions[v * 3 + axis];
                distance += offset * offset;
            }
            total += std::sqrt(distance);
            ++counted;
        }
    }
    return counted ? total / double(counted) : std::numeric_limits<double>::infinity();
}

// Copies of one skeleton saved under other names: same bones, order, parents and bind pose (to a millimetre).
inline bool SameSkeleton(const RZHierarchy& a, const RZHierarchy& b)
{
    if (a.bones.size() != b.bones.size())
        return false;
    for (size_t i = 0; i < a.bones.size(); ++i)
    {
        const auto &first = a.bones[i], &second = b.bones[i];
        if (first.name != second.name || first.parent != second.parent)
            return false;
        const auto x = first.bind.Matrix(), y = second.bind.Matrix();
        for (int cell = 0; cell < 16; ++cell)
            if (std::abs(x.m[cell / 4][cell % 4] - y.m[cell / 4][cell % 4]) > 1e-3f)
                return false;
    }
    return true;
}

// The candidate whose bones fit the skin best, or -1 when none sits within a fifth of the model's size or a different
// skeleton fits about as well. Ties between copies of the same skeleton go to the earliest candidate.
inline int BestFittingRig(const RZGeometrySkin& skin, const RZGeometry& geometry, const std::vector<RZHierarchy>& rigs,
                          const std::vector<size_t>& candidates)
{
    if (candidates.empty())
        return -1;
    std::vector<double> error;
    size_t best = 0;
    for (size_t i = 0; i < candidates.size(); ++i)
    {
        error.push_back(SkinFitError(skin, geometry, rigs.at(candidates[i])));
        if (error[i] < error[best])
            best = i;
    }
    const BUAABB bounds = geometry.Bounds();
    const double size = std::max({bounds.mMax.x - bounds.mMin.x, bounds.mMax.y - bounds.mMin.y,
                                  bounds.mMax.z - bounds.mMin.z});
    if (!std::isfinite(error[best]) || !(error[best] <= size / 5))
        return -1;
    for (size_t i = 0; i < candidates.size(); ++i)
        if (i != best && error[i] < error[best] * 1.05 && !SameSkeleton(rigs[candidates[i]], rigs[candidates[best]]))
            return -1;
    for (size_t i = 0; i < best; ++i)
        if (SameSkeleton(rigs[candidates[i]], rigs[candidates[best]]))
            return int(candidates[i]);
    return int(candidates[best]);
}
