#include "terrain/TerrainSurfaceLayers.h"

#include "core/ShaderProgram.h"

#include <glad/glad.h>
#include <glm/glm.hpp>
#include <spdlog/spdlog.h>
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <thread>
#include <vector>

#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif

namespace
{
    constexpr const char* kLayerNames[TerrainSurfaceLayers::Count] = {"grass", "soil", "gravel", "rock", "sediment"};

    /// Average colour (0-1, sRGB) photos are graded to. The photos come from different places and light; without a
    /// common grade the grass looks dead and the soil almost black next to the other layers.
    constexpr float kPhotoMean[TerrainSurfaceLayers::Count][3] = {
        {0.31f, 0.37f, 0.16f}, {0.36f, 0.28f, 0.20f}, {0.44f, 0.41f, 0.37f}, {0.50f, 0.47f, 0.43f}, {0.60f, 0.53f, 0.42f}};

    struct LayerPixels
    {
        std::vector<unsigned char> albedo; // RGBA: colour + height
        std::vector<unsigned char> detail; // RGBA: normal.xy, roughness, ao
    };

    unsigned char ToByte(float v) { return static_cast<unsigned char>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

    // ── Photo textures ──────────────────────────────────────────────────────────────────────────────

    /// Loads an image as `channels` bytes per pixel, box/bilinear-resampled to size x size.
    bool LoadImage(const std::filesystem::path& path, int size, int channels, std::vector<unsigned char>& out)
    {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec))
            return false;
        int w = 0, h = 0, n = 0;
        stbi_set_flip_vertically_on_load(0);
        unsigned char* data = stbi_load(path.string().c_str(), &w, &h, &n, channels);
        if (!data)
        {
            spdlog::error("[TerrainSurfaceLayers] Cannot read {}: {}", path.string(), stbi_failure_reason());
            return false;
        }
        out.resize(static_cast<size_t>(size) * size * channels);
        if (w == size && h == size)
            std::copy(data, data + out.size(), out.begin());
        else
            for (int y = 0; y < size; ++y)
                for (int x = 0; x < size; ++x)
                {
                    const float fx = (x + 0.5f) * w / size - 0.5f, fy = (y + 0.5f) * h / size - 0.5f;
                    const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
                    const float tx = fx - x0, ty = fy - y0;
                    for (int c = 0; c < channels; ++c)
                    {
                        const auto at = [&](int px, int py) {
                            return static_cast<float>(data[(((py + h) % h) * w + (px + w) % w) * channels + c]);
                        };
                        const float v = (at(x0, y0) * (1 - tx) + at(x0 + 1, y0) * tx) * (1 - ty) +
                                        (at(x0, y0 + 1) * (1 - tx) + at(x0 + 1, y0 + 1) * tx) * ty;
                        out[(static_cast<size_t>(y) * size + x) * channels + c] = static_cast<unsigned char>(v + 0.5f);
                    }
                }
        stbi_image_free(data);
        return true;
    }

    bool LoadPhotoLayer(const std::string& directory, int layer, int size, LayerPixels& out)
    {
        const std::string name = kLayerNames[layer];
        const std::filesystem::path base(directory);
        std::vector<unsigned char> diff, normal, rough, disp;
        if (!LoadImage(base / (name + "_diff.jpg"), size, 3, diff))
            return false;
        const bool hasNormal = LoadImage(base / (name + "_nor_gl.jpg"), size, 3, normal);
        const bool hasRough  = LoadImage(base / (name + "_rough.jpg"), size, 1, rough);
        const bool hasDisp   = LoadImage(base / (name + "_disp.jpg"), size, 1, disp);

        // Displacement maps rarely use the full range; stretch them so layers blend with comparable heights.
        unsigned char lo = 0, hi = 255;
        if (hasDisp)
        {
            const auto [a, b] = std::minmax_element(disp.begin(), disp.end());
            lo = *a;
            hi = std::max<unsigned char>(*b, static_cast<unsigned char>(std::min(255, lo + 1)));
        }
        const size_t pixels = static_cast<size_t>(size) * size;
        out.albedo.resize(pixels * 4);
        out.detail.resize(pixels * 4);
        float gain[3];
        for (int c = 0; c < 3; ++c)
        {
            double sum = 0.0;
            for (size_t i = 0; i < pixels; ++i)
                sum += diff[i * 3 + c];
            const double mean = std::max(sum / (255.0 * static_cast<double>(pixels)), 0.02);
            gain[c] = std::clamp(kPhotoMean[layer][c] / static_cast<float>(mean), 0.4f, 2.5f);
        }
        for (size_t i = 0; i < pixels; ++i)
        {
            const float height = hasDisp ? static_cast<float>(disp[i] - lo) / static_cast<float>(hi - lo) : 0.5f;
            for (int c = 0; c < 3; ++c)
                out.albedo[i * 4 + c] = ToByte(static_cast<float>(diff[i * 3 + c]) / 255.0f * gain[c]);
            out.albedo[i * 4 + 3] = ToByte(height);
            out.detail[i * 4 + 0] = hasNormal ? normal[i * 3 + 0] : 128;
            out.detail[i * 4 + 1] = hasNormal ? normal[i * 3 + 1] : 128;
            out.detail[i * 4 + 2] = hasRough ? rough[i] : 220;
            out.detail[i * 4 + 3] = ToByte(0.55f + 0.45f * std::sqrt(height));
        }
        return true;
    }

    // ── Procedural fallback (tileable) ──────────────────────────────────────────────────────────────

    uint32_t Hash(uint32_t x, uint32_t y, uint32_t seed)
    {
        uint32_t h = x * 374761393u + y * 668265263u + seed * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h ^ (h >> 16);
    }
    float Hash01(int x, int y, int period, uint32_t seed)
    {
        const auto wrap = [period](int v) { return static_cast<uint32_t>(((v % period) + period) % period); };
        return static_cast<float>(Hash(wrap(x), wrap(y), seed) & 0xFFFFFFu) / 16777215.0f;
    }

    /// Value noise on [0,1)^2 with `period` cells per tile.
    float Noise(glm::vec2 p, int period, uint32_t seed)
    {
        p *= static_cast<float>(period);
        const int x = static_cast<int>(std::floor(p.x)), y = static_cast<int>(std::floor(p.y));
        glm::vec2 f = p - glm::vec2(x, y);
        f = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
        return glm::mix(glm::mix(Hash01(x, y, period, seed), Hash01(x + 1, y, period, seed), f.x),
                        glm::mix(Hash01(x, y + 1, period, seed), Hash01(x + 1, y + 1, period, seed), f.x), f.y);
    }
    float Fbm(glm::vec2 p, int period, int octaves, uint32_t seed)
    {
        float sum = 0.0f, amp = 0.5f, total = 0.0f;
        for (int i = 0; i < octaves; ++i, amp *= 0.5f, period *= 2)
        {
            sum += amp * Noise(p, period, seed + static_cast<uint32_t>(i) * 17u);
            total += amp;
        }
        return sum / total;
    }

    struct Cell { float f1; float f2; float id; };
    /// Worley noise: distances to the two closest feature points and a random id of the closest one.
    Cell Worley(glm::vec2 p, int period, uint32_t seed)
    {
        p *= static_cast<float>(period);
        const int x = static_cast<int>(std::floor(p.x)), y = static_cast<int>(std::floor(p.y));
        Cell c{9.0f, 9.0f, 0.0f};
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i)
            {
                const glm::vec2 q(x + i + 0.15f + 0.7f * Hash01(x + i, y + j, period, seed),
                                  y + j + 0.15f + 0.7f * Hash01(x + i, y + j, period, seed + 1u));
                const float d = glm::length(q - p);
                if (d < c.f1)
                {
                    c.f2 = c.f1;
                    c.f1 = d;
                    c.id = Hash01(x + i, y + j, period, seed + 2u);
                }
                else
                    c.f2 = std::min(c.f2, d);
            }
        return c;
    }

    struct Texel { glm::vec3 color; float height; float roughness; };

    /// Rounded stones of one size: height 0 in the gaps, up to 1 on top of a stone.
    float Stones(const Cell& c) { return std::sqrt(std::clamp((c.f2 - c.f1) * 2.2f, 0.0f, 1.0f)) * (0.55f + 0.45f * c.id); }

    Texel Generate(int layer, glm::vec2 uv)
    {
        const float fine = Fbm(uv, 64, 4, 11u);
        const float mid = Fbm(uv, 8, 5, 23u);
        switch (layer)
        {
        case TerrainSurfaceLayers::Grass:
        {
            // Blades: strongly stretched noise in a direction that varies from clump to clump.
            const Cell clump = Worley(uv + 0.02f * glm::vec2(mid, fine), 22, 31u);
            const float s1 = Noise(glm::vec2(uv.x + 0.06f * uv.y * 0.0f, uv.y * 0.125f), 256, 41u);
            const float s2 = Noise(glm::vec2(uv.x * 0.125f, uv.y), 256, 43u);
            const float blade = glm::mix(s1, s2, glm::smoothstep(0.35f, 0.65f, clump.id));
            const float h = std::clamp(0.55f * blade + 0.30f * (1.0f - clump.f1) + 0.25f * fine, 0.0f, 1.0f);
            glm::vec3 c = glm::mix(glm::vec3(0.16f, 0.22f, 0.07f), glm::vec3(0.42f, 0.50f, 0.20f), h);
            c = glm::mix(c, glm::vec3(0.52f, 0.50f, 0.26f), 0.35f * glm::smoothstep(0.55f, 0.8f, mid));
            return {c, h, 0.92f};
        }
        case TerrainSurfaceLayers::Soil:
        {
            const Cell crumbs = Worley(uv, 70, 51u);
            const float h = std::clamp(0.45f * mid + 0.3f * fine + 0.3f * Stones(crumbs) * crumbs.id, 0.0f, 1.0f);
            return {glm::mix(glm::vec3(0.24f, 0.17f, 0.11f), glm::vec3(0.52f, 0.40f, 0.28f), h), h, 0.95f};
        }
        case TerrainSurfaceLayers::Gravel:
        {
            const Cell big = Worley(uv + 0.01f * mid, 18, 61u), small = Worley(uv, 52, 67u);
            const float hb = big.id > 0.45f ? Stones(big) : 0.0f, hs = 0.6f * Stones(small);
            const float h = std::max(hb, hs);
            const float id = hb > hs ? big.id : small.id;
            glm::vec3 c = glm::mix(glm::vec3(0.40f, 0.37f, 0.33f), glm::vec3(0.68f, 0.65f, 0.60f), id);
            c = glm::mix(c, glm::vec3(0.55f, 0.46f, 0.37f), 0.4f * Hash01(static_cast<int>(id * 997.0f), 3, 4096, 71u));
            return {c * (0.35f + 0.65f * h) * (0.85f + 0.3f * fine), h, 0.85f};
        }
        case TerrainSurfaceLayers::Rock:
        {
            // Layered limestone: ridged noise, cracks between blocks, weathering stains.
            const glm::vec2 warp = uv + 0.22f * glm::vec2(Fbm(uv, 4, 6, 81u), Fbm(uv, 4, 6, 83u));
            const Cell block = Worley(warp, 4, 87u);
            // Only some block borders are open cracks, otherwise the rock looks like paving.
            const float open = glm::smoothstep(0.45f, 0.62f, Fbm(uv, 5, 3, 97u));
            const float crack = 1.0f - open * (1.0f - glm::smoothstep(0.0f, 0.05f, block.f2 - block.f1));
            const float ridge = 1.0f - std::abs(2.0f * Fbm(warp, 10, 6, 89u) - 1.0f);
            const float h = std::clamp((0.10f + 0.2f * block.id + 0.45f * ridge + 0.25f * fine) * (0.45f + 0.55f * crack), 0.0f, 1.0f);
            glm::vec3 c = glm::mix(glm::vec3(0.40f, 0.39f, 0.37f), glm::vec3(0.72f, 0.70f, 0.66f), 0.6f * ridge + 0.4f * fine);
            c = glm::mix(c, glm::vec3(0.50f, 0.42f, 0.33f), 0.5f * glm::smoothstep(0.5f, 0.75f, mid));
            return {c * (0.4f + 0.6f * crack), h, 0.82f};
        }
        default:
        {
            const Cell pebble = Worley(uv, 40, 91u);
            const float p = pebble.id > 0.72f ? Stones(pebble) : 0.0f;
            const float h = std::clamp(0.35f * mid + 0.25f * fine + 0.5f * p, 0.0f, 1.0f);
            const glm::vec3 sand = glm::mix(glm::vec3(0.55f, 0.47f, 0.36f), glm::vec3(0.74f, 0.67f, 0.54f), 0.5f * (mid + fine));
            return {glm::mix(sand, glm::vec3(0.56f, 0.54f, 0.50f), glm::smoothstep(0.2f, 0.5f, p)), h, 0.93f};
        }
        }
    }

    void GenerateLayer(int layer, int size, LayerPixels& out)
    {
        const size_t pixels = static_cast<size_t>(size) * size;
        out.albedo.resize(pixels * 4);
        out.detail.resize(pixels * 4);
        std::vector<float> height(pixels);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
            {
                const size_t i = static_cast<size_t>(y) * size + x;
                const Texel t = Generate(layer, (glm::vec2(x, y) + 0.5f) / static_cast<float>(size));
                height[i] = t.height;
                for (int c = 0; c < 3; ++c)
                    out.albedo[i * 4 + c] = ToByte(t.color[c]);
                out.albedo[i * 4 + 3] = ToByte(t.height);
                out.detail[i * 4 + 2] = ToByte(t.roughness);
                out.detail[i * 4 + 3] = ToByte(0.45f + 0.55f * std::sqrt(std::clamp(t.height, 0.0f, 1.0f)));
            }
        const float strength = 0.012f * static_cast<float>(size);
        const auto at = [&](int x, int y) { return height[static_cast<size_t>((y + size) % size) * size + (x + size) % size]; };
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
            {
                // OpenGL normal-map convention: green points up in the image, i.e. towards smaller y.
                const glm::vec3 n = glm::normalize(glm::vec3((at(x - 1, y) - at(x + 1, y)) * strength * 0.5f,
                                                             (at(x, y + 1) - at(x, y - 1)) * strength * 0.5f, 1.0f));
                const size_t i = (static_cast<size_t>(y) * size + x) * 4;
                out.detail[i + 0] = ToByte(n.x * 0.5f + 0.5f);
                out.detail[i + 1] = ToByte(n.y * 0.5f + 0.5f);
            }
    }

    GLuint CreateArray(GLenum internalFormat, int size, int layers)
    {
        GLuint id = 0;
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D_ARRAY, id);
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, static_cast<GLint>(internalFormat), size, size, layers, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
        return id;
    }

    bool HasAnisotropicFiltering()
    {
        GLint count = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &count);
        for (GLint i = 0; i < count; ++i)
        {
            const auto* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
            if (name && std::string(name).find("texture_filter_anisotropic") != std::string::npos)
                return true;
        }
        return false;
    }
}

TerrainSurfaceLayers::~TerrainSurfaceLayers() { Release(); }

void TerrainSurfaceLayers::Release()
{
    if (m_albedo)
        glDeleteTextures(1, &m_albedo);
    if (m_detail)
        glDeleteTextures(1, &m_detail);
    m_albedo = m_detail = 0;
}

bool TerrainSurfaceLayers::Load(const std::string& directory, int size)
{
    Release();
    m_photoLayers = 0;

    std::vector<LayerPixels> layers(Count);
    std::vector<std::thread> workers;
    for (int i = 0; i < Count; ++i)
    {
        if (LoadPhotoLayer(directory, i, size, layers[static_cast<size_t>(i)]))
            ++m_photoLayers;
        else
            workers.emplace_back([i, size, &layers] { GenerateLayer(i, size, layers[static_cast<size_t>(i)]); });
    }
    for (std::thread& w : workers)
        w.join();

    const bool anisotropic = HasAnisotropicFiltering();
    GLint unpack = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpack);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    const auto upload = [&](GLenum format, bool albedo) {
        const GLuint id = CreateArray(format, size, Count);
        for (int i = 0; i < Count; ++i)
        {
            const LayerPixels& l = layers[static_cast<size_t>(i)];
            glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, i, size, size, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                            albedo ? l.albedo.data() : l.detail.data());
        }
        glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
        if (anisotropic)
            glTexParameterf(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_ANISOTROPY_EXT, 4.0f);
        return id;
    };
    glActiveTexture(GL_TEXTURE0);
    m_albedo = upload(GL_SRGB8_ALPHA8, true);
    m_detail = upload(GL_RGBA8, false);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, unpack);

    spdlog::info("[TerrainSurfaceLayers] {} layers ({} from photos in {}, the rest generated)", static_cast<int>(Count),
                 m_photoLayers, directory);
    return IsValid();
}

void TerrainSurfaceLayers::Bind() const
{
    glActiveTexture(GL_TEXTURE0 + kAlbedoUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, m_albedo);
    glActiveTexture(GL_TEXTURE0 + kDetailUnit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, m_detail);
    glActiveTexture(GL_TEXTURE0);
}

void TerrainSurfaceLayers::SetSamplerUniforms(const ShaderProgram& shader)
{
    shader.SetUniform("u_LayerAlbedo", kAlbedoUnit);
    shader.SetUniform("u_LayerDetail", kDetailUnit);
}
