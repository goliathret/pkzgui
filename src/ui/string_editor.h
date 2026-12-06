#pragma once
#include "package/string_table.h"

class StringEditor
{
public:
    void Update(const PackageSession& session);
    bool IsActive() const { return table != nullptr; }
    void Draw(PackageSession& session);

private:
    SelectionKey shown;
    const CMChunk* table = nullptr;
    struct Row { size_t entry, sub; std::string label, text; };
    std::vector<Row> rows;
    int selected = -1;
    std::string draft;
    std::string error;
};
