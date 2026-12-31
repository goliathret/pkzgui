#pragma once
#include "app/app_menu.h"
#include "audio/audio.h"
#include "audio/stream_browser.h"
#include "audio/stream_export.h"
#include "hud/hud_preview.h"
#include "mod/mod_preview.h"
#include "model/model_picture.h"
#include "model/model_preview.h"
#include "package/bulk_export.h"
#include "package/package_session.h"
#include "package/package_catalog.h"
#include "package/package_search.h"
#include "scene/scene_preview.h"
#include "texture/texture.h"
#include "Resource/TextureUsage.h"
#include "Resource/ResourceLookup.h"
#include "Resource/RZParamGraph.h"
#include "Resource/RZAnimCue.h"
#include "ui/widgets.h"
#include "ui/string_editor.h"
#include <deque>
#include <optional>
#include <string>

struct GLFWwindow;

class Workspace
{
public:
    explicit Workspace(GLFWwindow* window);
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;

    void Open(const std::string& path);
    void Execute(Command command);
    void Draw(bool& back);
    void DrawEmbedded();
    void UpdateMenus(AppMenu& menu) const;
    bool ShowPackageCatalog();
    void BrowseStreams(std::filesystem::path path = {});
    bool HasUnsavedPackages() const;
    bool IsReady() const;
    bool IsPackageOpen(const std::string& path) const;

private:
    enum class DependencyDialog { None, Scene, References };

    struct PaneSizes
    {
        float chunksWidth = 280.0f;
        float inspectorWidth = 340.0f;
        float logHeight = 200.0f;
        float lowerInspectorHeight = 300.0f;
    };

    struct TextureReplacement
    {
        std::string path;
        int width = 0;
        int height = 0;
        bool dds = false;
    };

    bool IsBusy() const;

    struct PackageSlot
    {
        PackageSession session;
        std::string title;
        std::string search;
    };

    void PollBackgroundWork();
    void LogSessionChanges();
    void LogStatusNow();
    void RefreshSelection();

    void OpenPackage(bool focus = true);
    void BeginPackageLoad(const std::string& path, bool focus);
    void AddPackage(PackageSession loaded, bool focus);
    void FocusPackage(size_t index);
    const PackageSession& PackageAt(size_t index) const;
    std::optional<size_t> FindOpenPackage(const std::string& path) const;
    std::vector<const PKPackage*> DependencyPackages() const;
    void SavePackage(Command command);
    void ExportChunk(const CMChunk& chunk);
    void OpenModPackage();
    void ExtractSelectedModFile();
    void BeginExtractAll();
    void ExtractSelectedTexture(ImageFormat format);
    void BeginTextureReplacement(ImageFormat format);
    void ApplyTextureReplacement();
    void ChooseModelPicture();
    void ApplyModelPicture();
    void ExtractSelectedAudio();
    void PlaySelectedAudio();
    void PlayCutscene();
    void DrawDependencyDialog();
    void RefreshAssetReferences(bool selectionChanged, const std::vector<const PKPackage*>& dependencies);
    void DrawAssetReferences();
    void DrawParamGraph();
    void DrawAnimCue();
    void NavigateAssetLink();
    void OpenAssetLink(const PKPackage& package, const CMChunk& chunk);
    std::vector<MissingResource> MissingAssetReferences() const;
    void CloseDependencyDialog();

    void PrepareFrame();
    void DrawPanels();
    void DrawDialogs();
    void DrawPackageCatalog(const CMChunk& chunk);
    std::map<uint32_t, std::string> CatalogNames() const;
    void PollStreams();
    void CloseStreams();
    void DrawStreams();
    void DrawStreamFields();
    void DrawExtractStreamsDialog();
    void ExtractStreams(const std::vector<size_t>& selection);
    void LoadCatalogEntry(uint32_t id, bool dependencies);

    void DrawMainColumn(float width, float height);
    void DrawChunkPanel();
    void DrawSortControls();
    void DrawSearchResults();
    void HandleChunkKeys();
    void DrawResourcePanel();
    void DrawLogPanel();
    void DrawInspectorColumn(float height);
    void DrawInspectorTitle();
    void DrawFields();
    void DrawPropertiesPanel();
    void DrawTextureReferencesPanel();
    void NavigateTextureReference();
    void DrawStatusBar(float height);

    void DrawBusyOverlay();
    void DrawReplaceTextureDialog();
    void DrawModelPictureDialog();
    void DrawExtractAllDialog();
    void DrawErrorDialog();

    GLFWwindow* window;
    PackageSession session;
    PackageSession incomingPackage;
    std::deque<std::string> pendingCatalogPackages;
    SelectionKey catalogKey;
    std::optional<PackageCatalog> catalog;
    std::optional<uint32_t> catalogEntry;
    std::string catalogError;
    char catalogFilter[128] = {};
    std::vector<PackageSlot> packages;
    size_t focusedPackage = 0;
    std::optional<size_t> requestedPackage;
    bool focusIncomingPackage = true;
    bool packageListChanged = false;
    bool revealFocusedPackage = false;
    DependencyDialog dependencyDialog = DependencyDialog::None;
    std::optional<SelectionKey> pendingAssetLink;
    std::optional<RZParamGraph> paramGraph;
    const CMChunk* shownGraph = nullptr;
    uint64_t graphRevision = 0;
    size_t graphNode = 0;
    std::string graphError;
    std::vector<ResourceReference> assetReferences;
    ResourceLocations assetLocations;
    std::string referenceError;
    bool showAnimCue = false;
    std::string cueError;
    std::vector<RZAnimCueEntry> cueEntries;
    TexturePreview texturePreview;
    StringEditor stringEditor;
    ModelPreview modelPreview;
    HudPreview hudPreview;
    ScenePreview scenePreview;
    ModPreview modPreview;
    AudioPlayer player;
    StreamBrowser streamBrowser;
    DebugLog log;
    PaneSizes panes;

    PackageSearch packageSearch;
    SelectionKey searchKey;
    char searchText[256] = {};
    bool focusSearch = false;
    ChunkSorter sorter;
    ChunkTree tree;
    int followResult = -1;
    TextureUsageIndex textureUsageIndex;
    SelectionKey usageIndexKey;
    SelectionKey usageSelection;
    std::vector<TextureUsageIndex::Usage> textureUsages;
    std::optional<TextureUsageIndex::Usage> pendingTextureReference;
    SelectionKey refreshed;
    std::optional<CMChunkResourceHeader> resource;
    std::optional<RZAudioSample> audio;
    std::string audioError;

    BulkExport bulkExport;
    BulkExportOptions extractOptions;
    std::optional<BulkExportCounts> extractCounts;
    StreamExportOptions streamOptions;
    bool choosingStreams = false;

    std::optional<TextureReplacement> replacement;
    std::optional<ModelPictureRequest> modelPicture;
    std::string loggedStatus;
    std::string loggedError;
    bool loggedLoading = false;
};
