#pragma once

#include "terrain/TerrainData.h"

/// CPU-only procedural terrain generation utilities.
///
/// This module is intentionally renderer-independent: it does not create GPU
/// resources and can be used by a future TerrainScene, mesh builder, editor UI,
/// tests, or vegetation system without depending on OpenGL.
namespace TerrainGenerator
{
    /// Generates a deterministic heightfield from the provided settings.
    ///
    /// Layer stack:
    /// - macro base noise for broad continents/valleys
    /// - low-frequency region mask to decide where mountains/plateaus appear
    /// - rolling-hill fBM for readable mid-frequency landforms
    /// - masked ridged fBM for mountain ranges
    /// - plateau shaping to flatten selected high regions
    /// - small detail noise with low amplitude
    ///
    /// Same settings and seed always produce byte-identical sample heights.
    [[nodiscard]] TerrainHeightfield GenerateHeightfield(
        const TerrainGenerationSettings& settings,
        const TerrainClassificationSettings& classificationSettings = {});

    /// Recomputes normals, slope, material zone, and placement masks for an
    /// existing heightfield. Useful after a later erosion pass edits heights.
    void RebuildDerivedData(TerrainHeightfield& heightfield,
                            const TerrainClassificationSettings& classificationSettings = {});

    /// Loads a greyscale PNG file as a heightfield.  Auto-detects 16-bit vs 8-bit.
    /// Applies settings.heightmapGamma as a power curve, then calls RebuildDerivedData
    /// so normals, slopes, material zones, and suitability masks are identical to
    /// the procedural path.  Image dimensions override settings.gridWidth/Height.
    [[nodiscard]] TerrainHeightfield LoadHeightmapFromPNG(
        const std::string& path,
        const TerrainGenerationSettings& settings,
        const TerrainClassificationSettings& classificationSettings = {});

    /// Describes an externally computed elevation grid (for example the output
    /// of a separate erosion simulator) that should be rendered as-is.
    struct ElevationGridDesc
    {
        uint32_t width  = 0; ///< Samples along X (grid columns)
        uint32_t height = 0; ///< Samples along Z (grid rows; row 0 = far edge / north)

        /// Row-major elevations in source units (e.g. metres): index = z * width + x.
        const float* elevation = nullptr;

        /// Optional row-major per-sample height change in source units
        /// (positive = deposition, negative = erosion). May be null.
        const float* elevationDelta = nullptr;

        /// Source elevation mapped to world Y = 0 and world Y = heightScale.
        /// Using the same pair for several grids (before/after) keeps them comparable.
        float referenceMin = 0.0f;
        float referenceMax = 1.0f;

        float worldWidth  = 512.0f; ///< World-space size along X
        float worldHeight = 512.0f; ///< World-space size along Z
        float heightScale = 80.0f;  ///< World-space Y of referenceMax
    };

    /// Builds a heightfield from an existing elevation grid without any of the
    /// procedural/blur/erosion passes, so the rendered surface matches the input
    /// exactly. Normals, slopes, material zones and masks are derived with
    /// RebuildDerivedData. erosionAmount/depositionAmount are filled from
    /// elevationDelta (source units) when it is provided.
    [[nodiscard]] TerrainHeightfield BuildHeightfieldFromElevation(
        const ElevationGridDesc& desc,
        const TerrainClassificationSettings& classificationSettings = {});
}
