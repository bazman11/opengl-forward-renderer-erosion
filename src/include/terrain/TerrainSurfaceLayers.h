#pragma once

#include <cstdint>
#include <string>

class ShaderProgram;

/// Ground material layers for terrain.frag (u_RealisticMaterials = 1): grass, soil, gravel, rock, sediment.
///
/// Two GL_TEXTURE_2D_ARRAYs, one slice per layer:
///   - albedo array : rgb = colour (sRGB), a = height (used for height-aware blending between layers)
///   - detail array : rg = tangent-space normal (OpenGL convention), b = roughness, a = ambient occlusion
///
/// Photo textures are read from "<directory>/<layer>_diff.jpg", "_nor_gl.jpg", "_rough.jpg", "_disp.jpg".
/// A layer whose files are missing is generated procedurally, so the terrain never renders untextured.
class TerrainSurfaceLayers
{
public:
    /// Keep in sync with LAYER_* in terrain_layers.glsl.
    enum Layer { Grass = 0, Soil, Gravel, Rock, Sediment, Count };

    /// Texture units outside the material (0-7) and environment (8-11) schema.
    static constexpr int kAlbedoUnit = 12;
    static constexpr int kDetailUnit = 13;

    TerrainSurfaceLayers() = default;
    ~TerrainSurfaceLayers();
    TerrainSurfaceLayers(const TerrainSurfaceLayers&)            = delete;
    TerrainSurfaceLayers& operator=(const TerrainSurfaceLayers&) = delete;

    /// Loads or generates all layers and uploads them. Needs a current GL context.
    bool Load(const std::string& directory, int size = 1024);

    /// Binds both arrays to their units. Call before drawing anything that uses them.
    void Bind() const;

    /// Points the sampler uniforms of a (bound) shader at the units above.
    static void SetSamplerUniforms(const ShaderProgram& shader);

    [[nodiscard]] bool IsValid() const { return m_albedo != 0 && m_detail != 0; }
    [[nodiscard]] int  PhotoLayerCount() const { return m_photoLayers; }

private:
    void Release();

    uint32_t m_albedo = 0;
    uint32_t m_detail = 0;
    int      m_photoLayers = 0;
};
