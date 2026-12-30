#pragma once

#include "audio/audio.h"
#include "model/model_renderer.h"
#include "Resource/RZCutscene.h"
#include "Resource/RZEffects.h"
#include "Resource/RZGeometrySkin.h"
#include <unordered_map>

struct ImVec2;

struct MissingResource
{
    uint32_t type, crc;
    std::string label;

    bool operator==(const MissingResource& other) const { return type == other.type && crc == other.crc; }
};

class ScenePreview
{
public:
    ~ScenePreview();
    void Update(const PackageSession& session, const std::optional<CMChunkResourceHeader>& owner,
                std::vector<const PKPackage*> packages);
    Command Draw(AudioPlayer& player, const std::optional<RZAudioSample>& audio);
    void DrawFields() const;
    bool IsActive() const { return active; }
    bool UsesDependencies() const { return scene || particle || trail; }
    bool IsPlaying() const { return playing; }
    const std::vector<MissingResource>& MissingResources() const { return missing; }
    void PlayScene(AudioPlayer& player, const std::optional<RZAudioSample>& audio);
    std::optional<RZAudioSample> AudioSample() const;
    const std::string& Error() const { return error; }

private:
    struct Resource
    {
        const PKPackage* package;
        const CMChunk* chunk;
        CMChunkResourceHeader header;
    };
    struct ActorView
    {
        std::string name, warning;
        std::optional<RZHierarchy> rig;
        std::optional<RZGeometrySkin> skin;
        RZGeometry bind, pose;
        size_t meshStart = 0;
        int cameraBone = -1;
    };

    void Clear();
    void ReleaseAssets();
    void RebuildAssets();
    std::optional<Resource> FindResource(uint32_t type, uint32_t crc) const;
    const ModelRenderer::Texture& Texture(uint32_t crc);
    void LoadActors();
    void AddMissingResource(uint32_t type, uint32_t crc, const char* label);
    void SampleActors(OrbitCamera& view);
    void DrawScene();
    void DrawCamera();
    void DrawEffect();
    void DrawParticle(const ImVec2& origin, const ImVec2& size);
    void DrawTrail(const ImVec2& origin, const ImVec2& size);
    bool DrawTimeline(float duration);
    void DrawViewport(bool path);
    void UpdateSceneTime(AudioPlayer& player, const std::optional<RZAudioSample>& audio);

    SelectionKey shown;
    std::optional<CMChunkResourceHeader> header;
    std::optional<RZCutscene> scene;
    std::optional<RZCameraTrack> cameraTrack;
    std::optional<RZParticle> particle;
    std::optional<RZMotionTrail> trail;
    std::vector<const PKPackage*> dependencies;
    std::vector<MissingResource> missing;
    std::string title, error, textureName;
    bool active = false, playing = false, soundFollows = false;
    bool followCamera = true, showSkeleton = false, frameOnDraw = true;
    bool dirty = true;
    int trailLayer = 0;
    float time = 0;
    OrbitCamera orbit;
    ModelRenderer renderer;
    std::unordered_map<uint32_t, ModelRenderer::Texture> textures;
    std::vector<ActorView> actors;
    std::vector<RZGeometry::Mesh> meshes;
    std::vector<ModelRenderer::MeshStyle> styles;
    std::vector<BUVector3> joints;
    std::vector<uint32_t> parents;
};
