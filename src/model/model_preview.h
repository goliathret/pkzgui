#pragma once
#include "model/model_renderer.h"
#include "model/skin_view.h"
#include "animation/animation_placement.h"
#include "animation/glb_animation.h"
#include "Resource/RZGeometrySkin.h"
#include "package/package_session.h"
#include "texture/texture_layers.h"
#include "Resource/RZGeometry.h"
#include "Resource/RZEnvironment.h"
#include "Resource/ResourceLookup.h"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <unordered_map>

struct GLFWwindow;
struct ImVec2;

class ModelPreview
{
public:
    ModelPreview() = default;
    ~ModelPreview();
    ModelPreview(const ModelPreview&) = delete;
    ModelPreview& operator=(const ModelPreview&) = delete;

    void Update(const PackageSession& session, bool viewingTexture = false,
                const std::vector<const PKPackage*>& packages = {});
    const CMChunk* TextureTarget(uint32_t samplerCRC) const;
    std::vector<ResourceReference> TextureReferences() const;
    bool HasMissingBaseTextures() const;
    std::string TextureSourceName(uint32_t crc) const;
    uint32_t AnimationHierarchyCRC() const { return animationHierarchyCRC; }
    ResourceLocation TakeTextureLink(const PackageSession& session);
    void Clear();
    // The 3D view with its overlay controls.
    void Draw();
    // Inspector pieces: model rows for the Fields tab, the material / texture layer stack for the Layers tab, and
    // the Properties panel for whatever the stack has selected.
    void DrawFields() const;
    void DrawLayers(PackageSession& session, GLFWwindow* window);
    void DrawProperties(PackageSession& session, GLFWwindow* window);
    std::vector<std::string> TakeLogMessages();

    void SetTextured(bool enabled);
    void SelectEnvironmentPart(size_t part);
    void SelectMaterial(size_t material);
    size_t EnvironmentPartCount() const { return environment ? environment->parts.size() : 0; }
    const std::string& EnvironmentPartName(size_t part) const { return environment->parts.at(part).name; }

    void LoadRetexture(size_t material, const std::string& path);
    void UsePackageTexture(size_t material);
    void UseRetexture(size_t material);
    void ClearRetexture(size_t material);
    void ApplyRetexture(PackageSession& session, size_t material);
    void SwapMaterials(PackageSession& session, size_t first, size_t second);
    void ApplyMaterialFlags(PackageSession& session, size_t material, uint32_t flags);
    void SetMaterialHidden(PackageSession& session, size_t material, bool hidden);
    bool MaterialHidden(size_t material) const;
    bool CanShowMaterial(size_t material) const { return HiddenEdit(material) != nullptr; }
    size_t MaterialMeshCount(size_t material) const;
    void AddLayer(size_t material, TextureLayer layer);
    void AddImageLayer(size_t material, const std::string& path);
    void RemoveLayer(size_t material, size_t layer);
    void MoveLayer(size_t material, size_t layer, int direction);
    void LayersChanged(size_t material);
    const std::vector<TextureLayer>& Layers(size_t material) const { return materials.at(material).layers; }
    BUPng::Image FlattenLayers(size_t material) const;
    void ExportLayers(size_t material, const std::string& path) const;
    void ApplyLayers(PackageSession& session, size_t material);
    void ExportGeometryObj(const std::string& path) const;
    void ExportGeometryGlb(const std::string& path, bool includeAnimation = true) const;
    size_t AnimationRigCount() const { return animationRigs.size(); }
    const std::string& AnimationRigName(size_t index) const { return animationRigs.at(index).name; }
    void SelectAnimationRig(size_t index);
    void UseRigPackage(std::unique_ptr<PKPackage> package, const std::string& path);
    void LoadRigPackage(const std::string& path);
    std::string RigPackageName() const;
    void SetAnimationGrounded(bool enabled);
    size_t AnimationCount() const { return animationChoices.size(); }
    const std::string& AnimationName(size_t index) const { return animationChoices.at(index).clip.name; }
    void SelectAnimation(size_t index);
    void ReplaceAnimationFromGlb(PackageSession& session, const std::string& path);
    void SetAnimationTime(float time);
    void SetAnimationPlaying(bool play);
    void ResetAnimation();
    void AdvanceAnimation(float seconds);
    float AnimationTime() const { return animationTime; }
    bool AnimationPlaying() const { return animationPlaying; }
    float AnimationDuration() const;
    void SetSkinShading(SkinShading shading);
    void SelectBone(int bone);
    void SetShowSkeleton(bool show);
    std::string GlbExportSummary() const;

    bool IsActive() const { return active && !browsingTexture; }
    const std::string& Name() const { return name; }
    const std::string& Error() const { return error; }
    const RZGeometry& Geometry() const { return geometry; }
    const std::optional<CMChunkResourceHeader>& PackageTexture(size_t material) const;
    size_t VertexCount() const { return vertexCount; }
    size_t TriangleCount() const { return triangleCount; }

private:
    static constexpr size_t kGeometryBudget = 128 * 1024 * 1024;
    static constexpr const char* kSkinPopup = "Skin view";

    struct MaterialState
    {
        std::optional<CMChunkResourceHeader> packageTexture;
        const PKPackage* texturePackage = nullptr;
        ModelRenderer::Texture texture;
        bool textureRequested = false;
        ModelRenderer::Texture retexture;
        std::string retexturePath;
        uint32_t retextureCRC = 0;
        bool useRetexture = false;
        bool alphaCutout = false;
        std::vector<TextureLayer> layers;
        BUPng::Image layerBase;
        ModelRenderer::Texture composite;
        bool compositeDirty = true;
    };

    // The index bytes a hide replaced, kept while the package stays open so the material can be shown again.
    struct HiddenMaterialEdit
    {
        const PKPackage* package = nullptr;
        CMChunkResourceHeader resource;
        RZGeometry::HiddenMaterial hidden;
    };

    const HiddenMaterialEdit* HiddenEdit(size_t material) const;
    void Load(const PKPackage& package, const CMChunkResourceHeader& resource);
    void LoadHierarchy(const PKPackage& package, const CMChunkResourceHeader& resource);
    void LoadHierarchyPose(const RZHierarchy& skeleton);
    void LoadAnimationPreview(const PKPackage& package, const CMChunkResourceHeader& resource);
    void HandleCameraInput(const ImVec2& origin, bool blocked);
    void FrameCamera(bool resetRotation = false);
    void RenderFrame(int width, int height);
    std::vector<ModelRenderer::MeshStyle> MeshStyles();
    unsigned int MaterialTexture(size_t index);
    unsigned int LayeredTexture(size_t index);
    BUPng::Image LayerBase(size_t index) const;
    void InvalidateLayerBase(size_t index);

    bool DrawOverlay(const ImVec2& origin, const ImVec2& size);
    void DrawOverlayControls(bool collapsed, bool insidePopup);
    void DrawMaterialCombo(const char* id);

    // model_inspector.cpp
    bool MaterialListed(size_t material) const;
    std::string TextureLabel(size_t material) const;
    void SelectLayer(size_t material, int layer);
    void DrawMaterialStack(PackageSession& session, size_t material);
    void DrawVisibilityToggle(PackageSession& session, size_t material);
    void DrawLayerToolbar(GLFWwindow* window);
    void DrawMaterialProperties(PackageSession& session, GLFWwindow* window, size_t material);
    void DrawTextureTools(PackageSession& session, GLFWwindow* window, size_t material);
    void DrawMaterialFlags(PackageSession& session, size_t material);
    void DrawLayerProperties(PackageSession& session, GLFWwindow* window, size_t material);
    void DrawFlattenActions(PackageSession& session, GLFWwindow* window, size_t material);
    void DrawGeometryIO(PackageSession& session, GLFWwindow* window);
    void Log(std::string message);
    void InitializeAnimations(const PKPackage& package, const CMChunkResourceHeader& resource);
    void ApplyAnimation();
    void DrawAnimationControls();
    void DrawSkinControls();
    void UpdateBonePose(const std::vector<BUMatrix>& world);
    int BoneAt(const ImVec2& origin, const ImVec2& size, const ImVec2& point) const;
    std::string BoneLabel(size_t bone) const;
    size_t SkinBoneCount() const;

    SelectionKey shown;
    PackageSession* editSession = nullptr;
    bool browsingTexture = false;
    ResourceLocations textureTargets;
    ResourceLocation textureLink;
    std::vector<const PKPackage*> loadedDependencies;
    const ResourceLocation* TextureLocation(uint32_t samplerCRC) const;
    void ResolveTextures(const PKPackage& package, const CMChunkResourceHeader& resource);
    std::optional<CMChunkResourceHeader> shownGeometry;
    std::vector<HiddenMaterialEdit> hiddenEdits;
    bool active = false;
    std::string name;
    std::string error;
    RZGeometry geometry;
    std::optional<RZEnvironment> environment;
    size_t environmentPart = 0;
    char environmentFilter[128] = {};
    std::vector<MaterialState> materials;
    size_t vertexCount = 0;
    size_t triangleCount = 0;

    bool isHierarchy = false;
    uint32_t animationHierarchyCRC = 0;
    std::vector<BUVector3> bonePositions;
    std::vector<uint32_t> boneParents;
    std::vector<std::string> boneNames;
    size_t boneCount = 0;
    struct AnimationChoice
    {
        RZHAnim clip;
        const CMChunk* resource;
        const PKPackage* package;
    };
    std::vector<RZHierarchy> animationRigs;
    std::vector<const PKPackage*> rigSources;
    std::unique_ptr<PKPackage> rigPackage;
    std::string rigPackagePath;
    int selectedRig = -1;
    BUMatrix animationPlacement;
    bool animationGrounded = true;
    std::optional<RZHierarchy> animationSkeleton;
    std::optional<RZGeometrySkin> animationSkin;
    std::optional<RZGeometry> bindGeometry;
    std::vector<AnimationChoice> animationChoices;
    std::optional<RZHAnim> animationClip;
    std::optional<GlbImportedAnimation> replacedGlbAnimation;
    float animationTime = 0;
    int selectedAnimation = -1;
    bool animationPlaying = false, animationLoop = true;
    std::optional<SkinSummary> skinSummary;
    SkinShading skinShading = SkinShading::Material;
    int selectedBone = -1;
    bool showSkeleton = false;
    bool vertexColorsDirty = true;
    char boneFilter[64] = {};

    ModelRenderer renderer;
    OrbitCamera camera;
    BUVector2 cameraViewport{1, 1};
    int cameraDragButton = -1;
    bool cameraPanning = false;
    bool frameOnDraw = true;
    int selectedMaterial = 0;
    float uvDivisor = 1024.0f;
    bool textured = true; // SHOW TEXTURES BY DEFAULT!! this was driving me crazy :(
    bool twoSided = true;
    bool overlayCollapsed = false;
    // Materials the game keeps invisible until it animates them stay out of textured view.
    bool showInvisibleMaterials = false;
    int selectedLayer = -1;
    bool renderDirty = true;
    std::vector<std::string> logMessages;
};

void ExportMaterialShaders(const CMChunkMaterialInfo& material, const std::string& path);
void ExportGeometryObj(const RZGeometry& geometry, const std::string& name, const std::string& path);
