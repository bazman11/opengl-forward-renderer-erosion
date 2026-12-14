#pragma once

#include "terrain/TerrainData.h"

#include <glm/glm.hpp>

/// Picking helpers for heightfield terrain (cursor picking, camera placement).
///
/// World mapping matches TerrainMeshBuilder: sample (x, z) sits at
///   wx = (x / (W - 1) - 0.5) * worldWidth,   wz = (z / (H - 1) - 0.5) * worldHeight,   wy = sample.height
/// so the terrain is centred on the origin.
namespace TerrainRaycast
{
    /// Terrain height at world (x, z), interpolated on the same triangles as the rendered mesh.
    /// Returns false (and leaves outHeight untouched) when the point is outside the terrain.
    bool SampleHeight(const TerrainHeightfield &heightfield, float worldX, float worldZ, float &outHeight);

    /// Intersects a ray with the heightfield surface.
    /// Marches the ray in half-cell steps inside the terrain bounds and refines the first crossing by bisection.
    /// @param origin   Ray origin (world space).
    /// @param dir      Ray direction (need not be normalized).
    /// @param outHit   World-space hit point.
    /// @return true when the ray hits the terrain.
    bool Raycast(const TerrainHeightfield &heightfield, const glm::vec3 &origin, const glm::vec3 &dir, glm::vec3 &outHit);
}
