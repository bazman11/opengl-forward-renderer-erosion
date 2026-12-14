#include "terrain/TerrainEnvironment.h"

#include "assets/AssetImporter.h"
#include "core/Camera.h"
#include "core/ShaderProgram.h"
#include "terrain/TerrainSurfaceLayers.h"

#include <glad/glad.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace
{
    struct WaterVertex
    {
        glm::vec3 position;
        float depth;
        glm::vec2 flow;
    };

    /// Fraction of sunlight reaching each sample: marches towards the sun over the height grid.
    std::vector<float> SunVisibility(const TerrainHeightfield& hf, const glm::vec3& sunTravelDirection)
    {
        const int W = static_cast<int>(hf.width), H = static_cast<int>(hf.height);
        std::vector<float> visible(static_cast<size_t>(W) * H, 1.0f);
        const glm::vec3 toSun = -glm::normalize(sunTravelDirection);
        const float cell = hf.settings.worldWidth / static_cast<float>(std::max(W - 1, 1));
        const glm::vec2 dir(toSun.x, toSun.z);
        const float horizontal = glm::length(dir);
        if (horizontal < 1e-4f || toSun.y <= 0.0f)
            return visible;
        const glm::vec2 step = dir / horizontal;
        const float rise = toSun.y / horizontal * cell; // world height gained per cell
        for (int z = 0; z < H; ++z)
            for (int x = 0; x < W; ++x)
            {
                const float h0 = hf.At(static_cast<uint32_t>(x), static_cast<uint32_t>(z)).height;
                float clearance = 1.0f;
                for (int k = 1; k <= 128; ++k)
                {
                    const float fk = static_cast<float>(k);
                    const int sx = static_cast<int>(std::lround(static_cast<float>(x) + step.x * fk));
                    const int sz = static_cast<int>(std::lround(static_cast<float>(z) + step.y * fk));
                    const float ray = h0 + rise * fk;
                    if (sx < 0 || sz < 0 || sx >= W || sz >= H || ray > hf.maxHeight)
                        break;
                    const float over = hf.At(static_cast<uint32_t>(sx), static_cast<uint32_t>(sz)).height - ray;
                    clearance = std::min(clearance, 1.0f - over / (0.15f * cell * fk + 1e-4f));
                    if (clearance <= 0.0f)
                        break;
                }
                visible[static_cast<size_t>(z) * W + x] = std::clamp(clearance, 0.0f, 1.0f);
            }
        return visible;
    }

    /// Saves the fixed-function state changed by Draw(); the render queue caches its own copy of that state.
    class ScopedState
    {
    public:
        ScopedState()
        {
            m_blend = glIsEnabled(GL_BLEND);
            m_cull = glIsEnabled(GL_CULL_FACE);
            m_depth = glIsEnabled(GL_DEPTH_TEST);
            m_offset = glIsEnabled(GL_POLYGON_OFFSET_FILL);
            glGetIntegerv(GL_DEPTH_FUNC, &m_depthFunc);
            glGetBooleanv(GL_DEPTH_WRITEMASK, &m_depthMask);
            glGetIntegerv(GL_BLEND_SRC_RGB, &m_src);
            glGetIntegerv(GL_BLEND_DST_RGB, &m_dst);
            glGetIntegerv(GL_POLYGON_MODE, m_polygonMode);
        }
        ~ScopedState()
        {
            Set(GL_BLEND, m_blend);
            Set(GL_CULL_FACE, m_cull);
            Set(GL_DEPTH_TEST, m_depth);
            Set(GL_POLYGON_OFFSET_FILL, m_offset);
            glDepthFunc(static_cast<GLenum>(m_depthFunc));
            glDepthMask(m_depthMask);
            glBlendFunc(static_cast<GLenum>(m_src), static_cast<GLenum>(m_dst));
            glPolygonMode(GL_FRONT_AND_BACK, static_cast<GLenum>(m_polygonMode[0]));
            glPolygonOffset(0.0f, 0.0f);
            glBindVertexArray(0);
            glActiveTexture(GL_TEXTURE0);
            ShaderProgram::Unbind();
        }
        ScopedState(const ScopedState&) = delete;
        ScopedState& operator=(const ScopedState&) = delete;

    private:
        static void Set(GLenum cap, GLboolean on)
        {
            if (on)
                glEnable(cap);
            else
                glDisable(cap);
        }
        GLboolean m_blend, m_cull, m_depth, m_offset, m_depthMask = GL_TRUE;
        GLint m_depthFunc = GL_LESS, m_src = GL_ONE, m_dst = GL_ZERO, m_polygonMode[2] = {GL_FILL, GL_FILL};
    };
}

TerrainEnvironment::~TerrainEnvironment()
{
    if (m_emptyVao) glDeleteVertexArrays(1, &m_emptyVao);
    if (m_waterVao) glDeleteVertexArrays(1, &m_waterVao);
    if (m_waterVbo) glDeleteBuffers(1, &m_waterVbo);
    if (m_waterEbo) glDeleteBuffers(1, &m_waterEbo);
    if (m_groundTexture) glDeleteTextures(1, &m_groundTexture);
}

bool TerrainEnvironment::Load()
{
    m_skyShader = AssetImporter::LoadShader("assets/shaders/terrain_sky.vert", "assets/shaders/terrain_sky.frag");
    m_waterShader = AssetImporter::LoadShader("assets/shaders/terrain_water.vert", "assets/shaders/terrain_water.frag");
    m_grassShader = AssetImporter::LoadShader("assets/shaders/terrain_grass.vert", "assets/shaders/terrain_grass.frag");
    if (!m_emptyVao)
        glGenVertexArrays(1, &m_emptyVao);
    const bool ok = m_skyShader && m_skyShader->IsValid() && m_waterShader && m_waterShader->IsValid() &&
                    m_grassShader && m_grassShader->IsValid();
    if (!ok)
        spdlog::error("[TerrainEnvironment] Sky/water/grass shaders failed to load");
    return ok;
}

void TerrainEnvironment::SetSurface(const SurfaceDesc& desc)
{
    if (!desc.heightfield || !desc.heightfield->IsValid())
        return;
    const TerrainHeightfield& hf = *desc.heightfield;
    m_width = hf.width;
    m_height = hf.height;
    m_worldSize = {hf.settings.worldWidth, hf.settings.worldHeight};
    m_unitsPerMeter = desc.unitsPerMeter;
    m_exaggeration = desc.verticalExaggeration;
    m_minWaterDepth = desc.minWaterDepth;

    const std::vector<float> sun = SunVisibility(hf, desc.sunDirection);
    std::vector<glm::vec4> ground(hf.samples.size());
    m_groundHeights.resize(hf.samples.size());
    for (size_t i = 0; i < ground.size(); ++i)
    {
        m_groundHeights[i] = hf.samples[i].height;
        ground[i] = {hf.samples[i].height, desc.heightDeltaMeters ? desc.heightDeltaMeters[i] : 0.0f,
                     desc.waterDepthMeters ? desc.waterDepthMeters[i] : 0.0f, sun[i]};
    }

    if (!m_groundTexture)
        glGenTextures(1, &m_groundTexture);
    glActiveTexture(GL_TEXTURE0 + kGroundUnit);
    glBindTexture(GL_TEXTURE_2D, m_groundTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, static_cast<GLsizei>(hf.width), static_cast<GLsizei>(hf.height), 0,
                 GL_RGBA, GL_FLOAT, ground.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glActiveTexture(GL_TEXTURE0);

    BuildWater(desc);
}

void TerrainEnvironment::BuildWater(const SurfaceDesc& desc)
{
    m_waterIndexCount = 0;
    if (!desc.waterDepthMeters)
        return;
    const TerrainHeightfield& hf = *desc.heightfield;
    const int W = static_cast<int>(hf.width), H = static_cast<int>(hf.height);
    const float yPerMeter = desc.unitsPerMeter * desc.verticalExaggeration;
    const float wetLimit = 0.5f * desc.minWaterDepth;
    const auto index = [W](int x, int z) { return static_cast<size_t>(z) * W + x; };
    const auto wet = [&](int x, int z) { return desc.waterDepthMeters[index(x, z)] > wetLimit; };

    std::vector<WaterVertex> vertices(hf.samples.size());
    for (int z = 0; z < H; ++z)
        for (int x = 0; x < W; ++x)
        {
            const size_t i = index(x, z);
            const float ground = hf.samples[i].height;
            float depth = desc.waterDepthMeters[i];
            glm::vec2 flow(desc.flowX ? desc.flowX[i] : 0.0f, desc.flowZ ? desc.flowZ[i] : 0.0f);
            if (!wet(x, z))
            {
                // Dry sample next to water: continue the neighbours' surface level into the bank. The terrain then
                // hides the surface where it rises above it, which gives a natural shoreline instead of cell steps.
                float level = 0.0f;
                int count = 0;
                glm::vec2 sumFlow(0.0f);
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dx = -1; dx <= 1; ++dx)
                    {
                        const int nx = x + dx, nz = z + dz;
                        if (nx < 0 || nz < 0 || nx >= W || nz >= H || !wet(nx, nz))
                            continue;
                        const size_t n = index(nx, nz);
                        level += hf.samples[n].height + desc.waterDepthMeters[n] * yPerMeter;
                        sumFlow += glm::vec2(desc.flowX ? desc.flowX[n] : 0.0f, desc.flowZ ? desc.flowZ[n] : 0.0f);
                        ++count;
                    }
                if (count > 0)
                {
                    // Never above the bank: water does not climb onto dry ground that lies lower downhill.
                    depth = std::min((level / static_cast<float>(count) - ground) / yPerMeter, 0.0f);
                    flow = sumFlow / static_cast<float>(count);
                }
                else
                    depth = 0.0f;
            }
            WaterVertex& v = vertices[i];
            v.position = {(static_cast<float>(x) / static_cast<float>(W - 1) - 0.5f) * m_worldSize.x,
                          ground + depth * yPerMeter,
                          (static_cast<float>(z) / static_cast<float>(H - 1) - 0.5f) * m_worldSize.y};
            v.depth = depth;
            v.flow = flow;
        }

    std::vector<uint32_t> indices;
    for (int z = 0; z + 1 < H; ++z)
        for (int x = 0; x + 1 < W; ++x)
        {
            if (!wet(x, z) && !wet(x + 1, z) && !wet(x, z + 1) && !wet(x + 1, z + 1))
                continue;
            const auto a = static_cast<uint32_t>(index(x, z)), b = static_cast<uint32_t>(index(x + 1, z));
            const auto c = static_cast<uint32_t>(index(x, z + 1)), d = static_cast<uint32_t>(index(x + 1, z + 1));
            indices.insert(indices.end(), {a, c, b, b, c, d}); // same diagonal as TerrainMeshBuilder
        }
    if (indices.empty())
        return;

    if (!m_waterVao)
    {
        glGenVertexArrays(1, &m_waterVao);
        glGenBuffers(1, &m_waterVbo);
        glGenBuffers(1, &m_waterEbo);
    }
    glBindVertexArray(m_waterVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_waterVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(WaterVertex)), vertices.data(),
                 GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_waterEbo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(uint32_t)), indices.data(),
                 GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(WaterVertex),
                          reinterpret_cast<void*>(offsetof(WaterVertex, position)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, sizeof(WaterVertex),
                          reinterpret_cast<void*>(offsetof(WaterVertex, depth)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(WaterVertex),
                          reinterpret_cast<void*>(offsetof(WaterVertex, flow)));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    m_waterIndexCount = static_cast<int>(indices.size());
}

void TerrainEnvironment::Draw(const FrameParams& frame) const
{
    if (!frame.camera)
        return;
    const ScopedState state;
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    if (frame.drawSky && m_skyShader && m_skyShader->IsValid())
    {
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
        m_skyShader->Bind();
        m_skyShader->SetUniform("u_Time", frame.time);
        glBindVertexArray(m_emptyVao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    if (frame.drawGrass)
        DrawGrass(frame);

    if (frame.drawWater && m_waterIndexCount > 0 && m_waterShader && m_waterShader->IsValid())
    {
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_FALSE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-1.0f, -2.0f);
        m_waterShader->Bind();
        m_waterShader->SetUniform("u_Time", frame.time);
        m_waterShader->SetUniform("u_UnitsPerMeter", m_unitsPerMeter);
        m_waterShader->SetUniform("u_MinDepth", m_minWaterDepth);
        m_waterShader->SetUniform("u_Turbidity", frame.turbidity);
        m_waterShader->SetUniform("u_FogDensity", frame.fogDensity);
        m_waterShader->SetUniform("u_FogColor", frame.fogColor);
        glBindVertexArray(m_waterVao);
        glDrawElements(GL_TRIANGLES, m_waterIndexCount, GL_UNSIGNED_INT, nullptr);
    }
}

void TerrainEnvironment::DrawGrass(const FrameParams& frame) const
{
    if (!m_groundTexture || !m_grassShader || !m_grassShader->IsValid() || !frame.layers || !frame.layers->IsValid())
        return;
    const glm::vec3 eye = frame.camera->GetPosition();
    const float fx = (eye.x / m_worldSize.x + 0.5f) * static_cast<float>(m_width - 1);
    const float fz = (eye.z / m_worldSize.y + 0.5f) * static_cast<float>(m_height - 1);
    const auto gx = static_cast<uint32_t>(std::clamp(fx, 0.0f, static_cast<float>(m_width - 1)));
    const auto gz = static_cast<uint32_t>(std::clamp(fz, 0.0f, static_cast<float>(m_height - 1)));
    const float above = (eye.y - m_groundHeights[static_cast<size_t>(gz) * m_width + gx]) / (m_unitsPerMeter * m_exaggeration);
    if (above > 60.0f) // blades are smaller than a pixel from here
        return;

    frame.layers->Bind();
    glActiveTexture(GL_TEXTURE0 + kGroundUnit);
    glBindTexture(GL_TEXTURE_2D, m_groundTexture);
    glActiveTexture(GL_TEXTURE0);

    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    m_grassShader->Bind();
    TerrainSurfaceLayers::SetSamplerUniforms(*m_grassShader);
    m_grassShader->SetUniform("u_Ground", kGroundUnit);
    m_grassShader->SetUniform("u_WorldSize", m_worldSize);
    m_grassShader->SetUniform("u_UnitsPerMeter", m_unitsPerMeter);
    m_grassShader->SetUniform("u_VerticalExaggeration", m_exaggeration);
    m_grassShader->SetUniform("u_RockDepth", frame.rockDepth);
    m_grassShader->SetUniform("u_SedimentDepth", frame.sedimentDepth);
    m_grassShader->SetUniform("u_ShowErosion", frame.showErosion ? 1.0f : 0.0f);
    m_grassShader->SetUniform("u_MinWaterDepth", frame.drawWater ? m_minWaterDepth : 1e9f);
    m_grassShader->SetUniform("u_Time", frame.time);
    m_grassShader->SetUniform("u_FogDensity", frame.fogDensity);
    m_grassShader->SetUniform("u_FogColor", frame.fogColor);

    // Rings around the camera: dense thin blades close by, sparse wide tufts further away.
    struct Ring { int side; float spacing; float inner; };
    static constexpr Ring kRings[] = {{260, 0.07f, 0.0f}, {240, 0.26f, 7.5f}, {220, 0.95f, 27.0f}};
    glBindVertexArray(m_emptyVao);
    for (const Ring& ring : kRings)
    {
        m_grassShader->SetUniform("u_Side", ring.side);
        m_grassShader->SetUniform("u_Spacing", ring.spacing);
        m_grassShader->SetUniform("u_InnerRadius", ring.inner);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 7, ring.side * ring.side);
    }
}
