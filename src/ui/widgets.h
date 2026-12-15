#pragma once
#include "Package/PKPackage.h"
#include "package/package_sort.h"
#include "imgui.h"
#include <cstdint>
#include <deque>
#include <string>

enum class SplitAxis
{
    Horizontal,
    Vertical,
};

void Splitter(const char* id, const ImVec2& size, SplitAxis axis, float& value, float direction = 1.0f);
bool BeginPanel(const char* id, const ImVec2& size, ImGuiWindowFlags flags = 0);
void PanelTitle(const char* title);
void SelectableText(const char* id, const std::string& text, bool wrap = true);

std::string HexString(uint64_t value);

// A collapsible inspector section; true while it is open.
bool InspectorSection(const char* label, bool defaultOpen = true);

// Drag to copy part of a value or right-click to copy the entire value.
bool BeginFieldTable(const char* id);
void EndFieldTable();
void FieldRow(const char* name, const std::string& value);

struct ChunkRow
{
    const CMChunk* chunk = nullptr;
    const CMChunk* parent = nullptr;
    bool open = false;
};

struct ChunkTree
{
    std::vector<ChunkRow> rows;
    const CMChunk* toggle = nullptr;
    bool toggleOpen = false;
    bool reveal = false;
    bool follow = false;
};

void KeepItemVisible();
void DrawChunkTree(const PKPackage& package, const CMChunk*& selected, ChunkSorter& sorter, ChunkTree& tree);

class DebugLog
{
public:
    void Add(std::string message);
    void Draw();

private:
    static constexpr size_t kCapacity = 200;

    std::deque<std::string> messages;
    std::string text;
    bool changed = false;
};
