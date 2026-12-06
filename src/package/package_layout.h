#pragma once
#include "Resource/ResourceHeader.h"

// Recalculate chunk positions after a size change and move resource pointers to their post-load chunks.
// Validation completes before any positions or pointers change.
void RelayoutPackage(PKPackage& package, uint64_t start = 0);
size_t RepairResourceOffsets(PKPackage& package);
const CMChunk* FindLibraryResource(const PKPackage& package, const CMChunkResourceHeader& resource);
