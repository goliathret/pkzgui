#pragma once
#include "Resource/ResourceHeader.h"

void RelayoutPackage(PKPackage& package, uint64_t start = 0);
size_t RepairResourceOffsets(PKPackage& package);
const CMChunk* FindLibraryResource(const PKPackage& package, const CMChunkResourceHeader& resource);
