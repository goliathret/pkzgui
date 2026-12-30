#pragma once
#include "package/package_session.h"
#include "Resource/RZStringTable.h"

const CMChunk* SelectedStringTable(const PackageSession& session);
RZStringTable ReadStringTable(const CMChunk& table);
void EditString(PackageSession& session, size_t entry, size_t substring, const std::string& utf8);
