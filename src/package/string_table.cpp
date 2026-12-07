#include "package/string_table.h"
#include "package/package_layout.h"

const CMChunk* SelectedStringTable(const PackageSession& session)
{
    if (!session.package || !session.selected)
        return nullptr;
    const auto& selected = *session.selected;
    if (selected.GetMaskedID() == StringTable)
        return &selected;
    if (const auto* table = selected.FindChild(StringTable))
        return table;
    const auto resource = session.SelectedResource();
    if (!resource || (resource->uiResourceType != RZStringTable::kResourceTypeStringTable &&
        resource->uiResourceType != 0x2C && selected.GetMaskedID() != StringTable_Header &&
        selected.GetMaskedID() != StringTable_Data))
        return nullptr;
    const auto* owner = FindLibraryResource(*session.package, *resource);
    if (owner && owner->FindChild(StringTable))
        return owner->FindChild(StringTable);
    const auto* post = session.package->FindRootAtOffset(resource->GetDataOffset());
    return post && post->GetMaskedID() == Gen_PostLoadData ? post->FindChild(StringTable) : nullptr;
}

RZStringTable ReadStrings(const CMChunk& table)
{
    const auto* header = table.FindChild(StringTable_Header);
    const auto* text = table.FindChild(StringTable_Data);
    if (!header || !text || text->data.size() % 2)
        throw std::runtime_error("Incomplete string table.");
    // Validate the variable counts before PKZLib allocates the entries and timed substrings.
    size_t at = 0;
    const auto count = header->Read<uint32_t>(at);
    if (count > (header->data.size() - at) / 8)
        throw std::runtime_error("Invalid string table entry count.");
    at += size_t(count) * 4;
    header->Read<uint32_t>(at);
    for (size_t i = 0; i < count; ++i)
    {
        const auto subs = header->Read<uint32_t>(at);
        if (subs > (header->data.size() - at) / 12)
            throw std::runtime_error("Invalid string table substring count.");
        for (size_t j = 0; j < subs; ++j)
        {
            const auto offset = header->Read<uint32_t>(at);
            if (offset >= text->data.size() / 2)
                throw std::runtime_error("Invalid string table text offset.");
            at += 8;
        }
    }
    return RZStringTable::Parse(table);
}

void EditString(PackageSession& session, size_t entry, size_t substring, const std::string& utf8)
{
    auto* table = const_cast<CMChunk*>(SelectedStringTable(session));
    const auto owner = session.SelectedResource();
    if (!table || !owner)
        throw std::runtime_error("Select a string table resource first.");
    auto strings = ReadStrings(*table);
    auto& value = strings.entries.at(entry).subs.at(substring).text;
    auto replacement = RZStringTable::FromUtf8(utf8);
    if (utf8.find('\0') != std::string::npos || RZStringTable::ToUtf8(replacement) != utf8)
        throw std::runtime_error("The replacement must be valid Unicode text.");
    if (replacement == value)
        return;
    value = std::move(replacement);
    auto rebuilt = strings.BuildTable(table->isLittleEndian, table->HasWideLength());
    auto& rebuiltData = rebuilt.children[1];
    if (!table->isLittleEndian && rebuiltData.data.size() % 4 != 0)
        rebuiltData.Append<uint16_t>(0);
    auto& header = table->FindChild(StringTable_Header)->data;
    auto& data = table->FindChild(StringTable_Data)->data;
    header.swap(rebuilt.children[0].data);
    data.swap(rebuiltData.data);
    try
    {
        RelayoutPackage(*session.package);
    }
    catch (...)
    {
        header.swap(rebuilt.children[0].data);
        data.swap(rebuiltData.data);
        throw;
    }
    session.MarkEdited("String updated in " + owner->GetName() + ".", *owner);
}
