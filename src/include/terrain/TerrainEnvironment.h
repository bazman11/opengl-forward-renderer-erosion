#pragma once

#include "terrain/TerrainData.h"

#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <vector>

class Camera;
class ShaderProgram;
class TerrainSurfaceLayers;

/// Sky, water surface and near-camera grass blades drawn over a terrain mesh.
/// Everything is drawn from Scene::OnPostRender(), i.e. into the HDR buffer after the opaque queue.
class TerrainEnvironment
{
public:
    /// Optional per-sample data, row-major like the heightfield. Pointers are only read inside SetSurface().
    struct SurfaceDesc
    {
        const TerrainHeightfield* heightfield = nullptr;
        const float* heightDeltaMeters = nullptr; ///< + deposition, - erosion; null = unchanged ground
        const float* waterDepthMeters  = nullptr; ///< null = no water
        const float* flowX = nullptr;             ///< [m/s] along +X; may be null
        const float* flowZ = nullptr;             ///< [m/s] along +Z; may be null
        float unitsPerMeter = 1.0f;
        float verticalExaggeration = 1.0f;
        float minWaterDepth = 0.05f;              ///< [m] thinner films are not drawn
        glm::vec3 sunDirection{-0.5f, -1.0f, -0.4f}; ///< travel direction of the sunlight
    };

    struct FrameParams
    {
        const Camera* camera = nullptr;
        const TerrainSurfaceLayers* layers = nullptr; ///< grass is skipped without it
        float time = 0.0f;
        float fogDensity = 0.0f;
        glm::vec3 fogColor{0.58f, 0.65f, 0.78f};
        float turbidity = 0.5f;
        float rockDepth = 0.5f;
        float sedimentDepth = 0.25f;
        bool showErosion = true;
        bool drawSky = true;
        bool drawWater = true;
        bool drawGrass = true;
    };

    TerrainEnvironment() = default;
    ~TerrainEnvironment();
    TerrainEnvironment(const TerrainEnvironment&)            = delete;
    TerrainEnvironment& operator=(const TerrainEnvironment&) = delete;

    /// Loads the shaders (assets/shaders/terrain_{sky,water,grass}.*). Needs a current GL context.
    bool Load();

    /// Rebuilds the water mesh and the ground lookup texture used to place grass.
    void SetSurface(const SurfaceDesc& desc);

    /// Draws sky, grass and water (in that order) and restores the GL state it changes.
    void Draw(const FrameParams& frame) const;

    [[nodiscard]] bool HasWater() const { return m_waterIndexCount > 0; }

private:
    void BuildWater(const SurfaceDesc& desc);
    void DrawGrass(const FrameParams& frame) const;

    /// Texture unit of the ground lookup texture (after the TerrainSurfaceLayers units).
    static constexpr int kGroundUnit = 14;

    std::shared_ptr<ShaderProgram> m_skyShader, m_waterShader, m_grassShader;
    uint32_t m_emptyVao = 0;
    uint32_t m_waterVao = 0, m_waterVbo = 0, m_waterEbo = 0;
    int      m_waterIndexCount = 0;
    uint32_t m_groundTexture = 0; ///< RGBA32F: world height, height change [m], water depth [m], sun visibility
    glm::vec2 m_worldSize{1.0f};
    float m_unitsPerMeter = 1.0f;
    float m_exaggeration = 1.0f;
    float m_minWaterDepth = 0.05f;
    std::vector<float> m_groundHeights;
    uint32_t m_width = 0, m_height = 0;
};
