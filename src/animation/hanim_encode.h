#pragma once
#include "Resource/RZHAnim.h"
#include "Resource/RZHierarchy.h"
#include "animation/glb_animation.h"
#include "package/package_session.h"
#include <string>

void ReplaceHAnimFromGlb(PackageSession& session, const CMChunk& resourceChunk, const RZHierarchy& skeleton,
                         const GlbImportedAnimation& glb, float sampleHz = 30.f);
