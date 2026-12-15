#include "ui/workspace.h"

void Workspace::PlayCutscene()
{
    if (scenePreview.IsPlaying() || scenePreview.MissingResources().empty())
    {
        scenePreview.PlayScene(player, audio);
        return;
    }
    OpenDependencyDialog(true);
}

void Workspace::OpenDependencyDialog(bool cutscene)
{
    sceneDependencyDialog = cutscene;
    referenceDependencyDialog = !cutscene;
}

void Workspace::CloseSceneDependencies()
{
    sceneDependencyDialog = referenceDependencyDialog = false;
    ImGui::CloseCurrentPopup();
}

void Workspace::DrawSceneDependencies()
{
    if (!sceneDependencyDialog && !referenceDependencyDialog)
        return;
    const char* popup = referenceDependencyDialog ? "Load asset packages" : "Load cutscene packages";
    ImGui::OpenPopup(popup);
    if (!ImGui::BeginPopupModal(popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;

    const auto needs = referenceDependencyDialog ? MissingAssetReferences() : scenePreview.MissingResources();
    const bool loading = incomingPackage.IsLoading();
    bool play = false;
    if (needs.empty() && !loading && session.error.empty() && (referenceDependencyDialog || scenePreview.Error().empty()))
    {
        play = sceneDependencyDialog;
        CloseSceneDependencies();
    }
    else
    {
        if (referenceDependencyDialog)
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
        if (sceneDependencyDialog && ImGui::Button("Play with loaded assets"))
        {
            play = true;
            CloseSceneDependencies();
        }
        ImGui::EndDisabled();
        if (sceneDependencyDialog)
            ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
            CloseSceneDependencies();
    }
    ImGui::EndPopup();
    if (play)
        try { scenePreview.PlayScene(player, audio); }
        catch (const std::exception& ex) { session.error = ex.what(); }
}
