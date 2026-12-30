#include "ui/workspace.h"

void Workspace::PlayCutscene()
{
    if (scenePreview.IsPlaying() || scenePreview.MissingResources().empty())
    {
        scenePreview.PlayScene(player, audio);
        return;
    }
    dependencyDialog = DependencyDialog::Scene;
}

void Workspace::CloseDependencyDialog()
{
    dependencyDialog = DependencyDialog::None;
    ImGui::CloseCurrentPopup();
}

void Workspace::DrawDependencyDialog()
{
    if (dependencyDialog == DependencyDialog::None)
        return;
    const bool references = dependencyDialog == DependencyDialog::References;
    const char* popup = references ? "Load asset packages" : "Load cutscene packages";
    ImGui::OpenPopup(popup);
    if (!ImGui::BeginPopupModal(popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;

    const auto needs = references ? MissingAssetReferences() : scenePreview.MissingResources();
    const bool loading = incomingPackage.IsLoading();
    bool play = false;
    if (needs.empty() && !loading && session.error.empty() && (references || scenePreview.Error().empty()))
    {
        play = !references;
        CloseDependencyDialog();
    }
    else
    {
        if (references)
            ImGui::Text("%zu references have no match in the open packages.", needs.size());
        else
            ImGui::Text("%zu cutscene assets have no match in the open packages.", needs.size());
        ImGui::BeginDisabled(loading);
        if (ImGui::Button("Pick package file..."))
            try { OpenPackage(false); }
            catch (const std::exception& ex) { session.error = ex.what(); }
        if (loading)
            ImGui::TextDisabled("Loading package...");
        if (ImGui::TreeNode("Unresolved references"))
        {
            for (const auto& need : needs)
                ImGui::Text("%s %s", need.label.c_str(), HexString(need.crc).c_str());
            ImGui::TreePop();
        }
        if (!references && ImGui::Button("Play with loaded assets"))
        {
            play = true;
            CloseDependencyDialog();
        }
        ImGui::EndDisabled();
        if (dependencyDialog == DependencyDialog::Scene)
            ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
            CloseDependencyDialog();
    }
    ImGui::EndPopup();
    if (play)
        try { scenePreview.PlayScene(player, audio); }
        catch (const std::exception& ex) { session.error = ex.what(); }
}
