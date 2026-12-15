#include "ui/workspace.h"
#include <algorithm>
#include <cctype>

namespace
{
const CMChunk* CatalogChunk(const PackageSession& session)
{
    const auto* root = session.package ? session.package->FindRoot(Root) : nullptr;
    return root ? root->FindChild(Gen_PackagesInfo) : nullptr;
}

std::string Lower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
    return value;
}
}

bool Workspace::ShowPackageCatalog()
{
    if (const auto* chunk = CatalogChunk(session))
    {
        OpenAssetLink(*session.package, *chunk);
        return true;
    }
    for (size_t i = 0; i < packages.size(); ++i)
    {
        const auto& pack = PackageAt(i);
        if (const auto* chunk = CatalogChunk(pack))
        {
            OpenAssetLink(*pack.package, *chunk);
            return true;
        }
    }
    return false;
}

void Workspace::LoadCatalogEntry(uint32_t id, bool dependencies)
{
    const auto directory = std::filesystem::u8path(session.path).parent_path();
    const auto order = dependencies ? catalog->LoadOrder(id) : std::vector<uint32_t>{id};
    std::deque<std::string> paths;
    for (uint32_t packageId : order)
    {
        const auto& entry = catalog->entries.at(packageId);
        auto path = CatalogPackagePath(directory, entry.name).u8string();
        if (path.empty())
        {
            catalogError = "Package file unavailable beside the catalog: " + entry.name;
            return;
        }
        if (packageId == id || !FindOpenPackage(path))
            paths.push_back(std::move(path));
    }
    catalogError.clear();
    pendingCatalogPackages = std::move(paths);
}

void Workspace::DrawPackageCatalog(const CMChunk& chunk)
{
    const SelectionKey key{session.package.get(), &chunk, session.revision};
    if (catalogKey != key)
    {
        catalogKey = key;
        catalog.reset();
        catalogEntry.reset();
        catalogFilter[0] = 0;
        catalogError.clear();
        try
        {
            catalog = PackageCatalog::Read(chunk);
            catalogEntry = catalog->entries.count(1) ? 1u : catalog->roots.front();
        }
        catch (const std::exception& error)
        {
            catalogError = error.what();
        }
    }

    ImGui::SeparatorText("Package catalog");
    if (!catalog)
    {
        ImGui::TextWrapped("%s", catalogError.c_str());
        return;
    }
    const bool editing = IsReady();
    ImGui::BeginDisabled(!editing);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##Catalog search", "Search packages by name or ID", catalogFilter, sizeof(catalogFilter));
    const auto query = Lower(catalogFilter);
    const float treeWidth = ImGui::GetContentRegionAvail().x * .55f;
    ImGui::BeginChild("Package hierarchy", ImVec2(treeWidth, 0), ImGuiChildFlags_Borders,
        ImGuiWindowFlags_HorizontalScrollbar);
    if (query.empty())
    {
        const auto draw = [&](const auto& self, uint32_t id, bool root) -> void {
            const auto& entry = catalog->entries.at(id);
            const bool leaf = entry.children.empty();
            auto flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
            if (leaf)
                flags |= ImGuiTreeNodeFlags_Leaf;
            if (root || id == 2)
                flags |= ImGuiTreeNodeFlags_DefaultOpen;
            if (catalogEntry == id)
                flags |= ImGuiTreeNodeFlags_Selected;
            ImGui::PushID(static_cast<int>(id));
            const bool expanded = ImGui::TreeNodeEx("##Package", flags, "%s", entry.name.c_str());
            if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
            {
                catalogEntry = id;
                catalogError.clear();
            }
            if (expanded)
            {
                for (uint32_t child : entry.children)
                    self(self, child, false);
                ImGui::TreePop();
            }
            ImGui::PopID();
        };
        for (uint32_t id : catalog->roots)
            draw(draw, id, true);
    }
    else
    {
        for (const auto& [id, entry] : catalog->entries)
        {
            if (Lower(entry.name).find(query) == std::string::npos && std::to_string(id) != query)
                continue;
            ImGui::PushID(static_cast<int>(id));
            if (ImGui::Selectable(entry.name.c_str(), catalogEntry == id))
            {
                catalogEntry = id;
                catalogError.clear();
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("Package details", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (catalogEntry)
    {
        const uint32_t id = *catalogEntry;
        const auto& entry = catalog->entries.at(id);
        const auto path = CatalogPackagePath(std::filesystem::u8path(session.path).parent_path(), entry.name);
        SelectableText("##Package name", entry.name);
        ImGui::TextDisabled("Package ID %u", id);
        if (path.empty())
            ImGui::TextDisabled("File unavailable beside this catalog");
        else
        {
            if (ImGui::Button("Open package"))
                LoadCatalogEntry(id, false);
            if (!entry.dependencies.empty() && ImGui::Button("Open with dependencies"))
                LoadCatalogEntry(id, true);
        }
        if (!catalogError.empty())
            ImGui::TextWrapped("%s", catalogError.c_str());
        if (!entry.dependencies.empty())
        {
            ImGui::SeparatorText("Direct dependencies");
            for (uint32_t dependency : entry.dependencies)
            {
                ImGui::PushID(static_cast<int>(dependency));
                if (ImGui::TextLink(catalog->entries.at(dependency).name.c_str()))
                {
                    catalogEntry = dependency;
                    catalogError.clear();
                }
                ImGui::PopID();
            }
        }
    }
    ImGui::EndChild();
    ImGui::EndDisabled();
}
