#pragma once
#include "Resource/RZHierarchy.h"
#include <string>
#include <vector>

struct GlbImportedAnimation
{
    std::string name;
    float duration = 0.f;
    std::vector<BUMatrix> SampleLocal(const RZHierarchy& skeleton, float time) const;
    std::vector<BUMatrix> SampleWorld(const RZHierarchy& skeleton, float time) const;
    size_t MappedBoneCount() const { return boneToNode.size(); }

    struct Vec3Key
    {
        float time = 0.f;
        float v[3] = {0, 0, 0};
    };
    struct QuatKey
    {
        float time = 0.f;
        float q[4] = {0, 0, 0, 1};
    };
    struct BoneTrack
    {
        std::vector<Vec3Key> translation;
        std::vector<QuatKey> rotation;
        std::vector<Vec3Key> scale;
    };
    std::vector<BoneTrack> tracks;
    std::vector<int> boneToNode;
};

GlbImportedAnimation LoadGlbAnimation(const std::string& path, const RZHierarchy& skeleton);
