#pragma once
#include "Resource/RZEnvironment.h"

size_t ExportEnvironmentGlb(const std::string& path, const PKPackage& package,
    const CMChunkResourceHeader& header, const RZEnvironment& environment);
