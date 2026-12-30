#pragma once
#include "model/orbit_camera.h"
#include "Resource/RZGeometry.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

struct Mat4;

constexpr float kIntegerUvScale = 1024.0f;

Mat4 ViewProjection(const OrbitCamera& camera, float aspect);

class ModelRenderer
{
public:
    static constexpr size_t kTextureBudget = 128 * 1024 * 1024;

    struct Texture
    {
        unsigned int id = 0;
        size_t bytes = 0;
    };

    struct MeshStyle
    {
        unsigned int texture = 0;
        float color[3] = { 1.0f, 1.0f, 1.0f };
        float uvDivisor = 1.0f;
        bool alphaCutout = false;
        bool visible = true;
        bool vertexColors = false;
    };

    struct BoneOverlay
    {
        const std::vector<BUVector3>* positions = nullptr;
        const std::vector<uint32_t>* parents = nullptr;
        int highlighted = -1;
    };

    ModelRenderer() = default;
    ~ModelRenderer();
    ModelRenderer(const ModelRenderer&) = delete;
    ModelRenderer& operator=(const ModelRenderer&) = delete;

    void Render(const std::vector<RZGeometry::Mesh>& meshes, const std::vector<MeshStyle>& styles,
        const OrbitCamera& camera, bool twoSided, int width, int height, const BoneOverlay* bones = nullptr);
    void RenderSkeleton(const std::vector<BUVector3>& positions, const std::vector<uint32_t>& parents,
        const OrbitCamera& camera, int width, int height, int highlighted = -1);
    void UpdateVertices(const std::vector<RZGeometry::Mesh>& meshes);
    void SetVertexColors(std::vector<std::vector<float>> colors);
    Texture UploadTexture(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height, bool clampToEdge = false);
    void DeleteTexture(Texture& texture);
    void Release();

    bool HasFrame(int width, int height) const { return framebuffer && frameWidth == width && frameHeight == height; }
    unsigned int FrameTexture() const { return colorTexture; }

private:
    struct GpuMesh
    {
        unsigned int vertexArray = 0;
        unsigned int positions = 0;
        unsigned int normals = 0;
        unsigned int texcoords = 0;
        unsigned int indices = 0;
        unsigned int colors = 0;
        size_t vertexCount = 0;
        bool hasColors = false;
    };

    void EnsureProgram();
    void EnsureFramebuffer(int width, int height);
    void EnsureGrid();
    void EnsureWhiteTexture();
    void EnsureSkeleton();
    void BeginFrame(int width, int height);
    void DrawGrid(const Mat4& modelViewProjection);
    void ResolveFrame(int width, int height);
    void DrawBones(const std::vector<BUVector3>& positions, const std::vector<uint32_t>& parents, int highlighted,
        const Mat4& modelViewProjection, const OrbitCamera& camera, bool overlay);
    void UploadMeshes(const std::vector<RZGeometry::Mesh>& meshes);
    void UploadVertexColors();
    void ReleaseFramebuffer();
    void ReleaseMultisampleFramebuffer();
    int Uniform(const char* name) const;

    std::vector<GpuMesh> gpuMeshes;
    std::vector<std::vector<float>> vertexColors;
    bool vertexColorsDirty = false;
    unsigned int program = 0;
    unsigned int framebuffer = 0;
    unsigned int colorTexture = 0;
    unsigned int depthBuffer = 0;
    unsigned int whiteTexture = 0;
    int frameWidth = 0;
    int frameHeight = 0;
    size_t textureBytes = 0;

    unsigned int msaaFramebuffer = 0;
    unsigned int msaaColorBuffer = 0;
    unsigned int msaaDepthBuffer = 0;
    int kMsaaSamples = 4;

    unsigned int gridProgram = 0;
    unsigned int gridVAO = 0;
    unsigned int gridVBO = 0;
    int gridVertexCount = 0;

    // fyi, i dont know if ill keep the line drawing
    // for skeletons, might go for a blender bone approach?
    unsigned int skeletonLineVAO = 0;
    unsigned int skeletonLineVBO = 0;
    unsigned int skeletonJointVAO = 0;
    unsigned int skeletonJointVBO = 0;
};
