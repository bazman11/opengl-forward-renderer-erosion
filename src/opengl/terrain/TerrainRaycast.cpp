#include "terrain/TerrainRaycast.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace TerrainRaycast
{
    bool SampleHeight(const TerrainHeightfield &hf, float worldX, float worldZ, float &outHeight)
    {
        if (!hf.IsValid() || hf.width < 2 || hf.height < 2)
            return false;
        const float worldW = hf.settings.worldWidth;
        const float worldH = hf.settings.worldHeight;
        if (!(worldW > 0.0f) || !(worldH > 0.0f))
            return false;

        const float fx = (worldX / worldW + 0.5f) * static_cast<float>(hf.width - 1);
        const float fz = (worldZ / worldH + 0.5f) * static_cast<float>(hf.height - 1);
        if (!(fx >= 0.0f) || !(fz >= 0.0f) || fx > static_cast<float>(hf.width - 1) || fz > static_cast<float>(hf.height - 1))
            return false;

        const uint32_t x0 = std::min(static_cast<uint32_t>(fx), hf.width - 2);
        const uint32_t z0 = std::min(static_cast<uint32_t>(fz), hf.height - 2);
        const float tx = fx - static_cast<float>(x0);
        const float tz = fz - static_cast<float>(z0);
        const float h00 = hf.At(x0, z0).height;
        const float h10 = hf.At(x0 + 1, z0).height;
        const float h01 = hf.At(x0, z0 + 1).height;
        const float h11 = hf.At(x0 + 1, z0 + 1).height;
        // Same triangles as TerrainMeshBuilder (diagonal from (x+1, z) to (x, z+1)), so the height matches the
        // rendered surface exactly and a camera at eye height never ends up below the mesh.
        if (tx + tz <= 1.0f)
            outHeight = h00 + (h10 - h00) * tx + (h01 - h00) * tz;
        else
            outHeight = h11 + (h01 - h11) * (1.0f - tx) + (h10 - h11) * (1.0f - tz);
        return true;
    }

    bool Raycast(const TerrainHeightfield &hf, const glm::vec3 &origin, const glm::vec3 &dirIn, glm::vec3 &outHit)
    {
        if (!hf.IsValid() || hf.width < 2 || hf.height < 2)
            return false;
        const float len = glm::length(dirIn);
        if (!(len > 0.0f))
            return false;
        const glm::vec3 dir = dirIn / len;

        // Terrain bounding box (heights from the samples; minHeight/maxHeight may be unset by some generators).
        float lo = std::numeric_limits<float>::max(), hi = -std::numeric_limits<float>::max();
        for (const TerrainSample &s : hf.samples)
        {
            lo = std::min(lo, s.height);
            hi = std::max(hi, s.height);
        }
        const glm::vec3 boxMin(-0.5f * hf.settings.worldWidth, lo - 1e-3f, -0.5f * hf.settings.worldHeight);
        const glm::vec3 boxMax(0.5f * hf.settings.worldWidth, hi + 1e-3f, 0.5f * hf.settings.worldHeight);

        // Slab test: [tEnter, tExit] is the part of the ray inside the box.
        float tEnter = 0.0f, tExit = std::numeric_limits<float>::max();
        for (int a = 0; a < 3; ++a)
        {
            if (std::abs(dir[a]) < 1e-12f)
            {
                if (origin[a] < boxMin[a] || origin[a] > boxMax[a])
                    return false;
                continue;
            }
            float t0 = (boxMin[a] - origin[a]) / dir[a];
            float t1 = (boxMax[a] - origin[a]) / dir[a];
            if (t0 > t1)
                std::swap(t0, t1);
            tEnter = std::max(tEnter, t0);
            tExit = std::min(tExit, t1);
            if (tEnter > tExit)
                return false;
        }

        // March in steps of half a cell; the surface is piecewise bilinear, so this finds every crossing
        // except grazing hits thinner than half a cell.
        const float cell = std::min(hf.settings.worldWidth / static_cast<float>(hf.width - 1),
                                    hf.settings.worldHeight / static_cast<float>(hf.height - 1));
        const float step = std::max(cell * 0.5f, 1e-5f);

        auto above = [&](float t, bool &valid) {
            const glm::vec3 p = origin + dir * t;
            float h = 0.0f;
            valid = SampleHeight(hf, p.x, p.z, h);
            return p.y - h;
        };

        bool valid = false;
        float tPrev = tEnter;
        float fPrev = above(tPrev, valid);
        if (valid && fPrev <= 0.0f)
        {
            // Ray starts below the surface (camera underground): report the entry point.
            outHit = origin + dir * tPrev;
            SampleHeight(hf, outHit.x, outHit.z, outHit.y);
            return true;
        }
        const float span = tExit - tEnter;
        const int steps = std::clamp(static_cast<int>(std::ceil(span / step)), 1, 1 << 18);
        for (int k = 1; k <= steps; ++k)
        {
            const float t = tEnter + span * (static_cast<float>(k) / static_cast<float>(steps));
            bool v = false;
            const float f = above(t, v);
            if (v && valid && f <= 0.0f)
            {
                float a = tPrev, b = t;
                for (int i = 0; i < 24; ++i)
                {
                    const float m = 0.5f * (a + b);
                    bool mv = false;
                    if (above(m, mv) > 0.0f)
                        a = m;
                    else
                        b = m;
                }
                outHit = origin + dir * b;
                return true;
            }
            tPrev = t;
            valid = v;
        }
        return false;
    }
}
