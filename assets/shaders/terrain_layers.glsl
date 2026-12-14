// Ground layers shared by terrain.frag and terrain_grass.vert.
// Soil profile from the surface down: grass, soil, gravel, rock. Erosion digs into it; deposition covers it with
// sediment. Keep LAYER_* in sync with TerrainSurfaceLayers::Layer.

const int LAYER_GRASS    = 0;
const int LAYER_SOIL     = 1;
const int LAYER_GRAVEL   = 2;
const int LAYER_ROCK     = 3;
const int LAYER_SEDIMENT = 4;

uniform float u_UnitsPerMeter       = 1.0;  // horizontal world units per metre
uniform float u_VerticalExaggeration = 1.0; // world Y is stretched by this factor
uniform float u_RockDepth           = 0.5;  // [m] lowering at which bare rock is fully exposed
uniform float u_SedimentDepth       = 0.25; // [m] raising at which the ground is fully covered by sediment
uniform float u_ShowErosion         = 1.0;  // 0 = ground before erosion (height change ignored)

float layerHash(vec2 p)
{
    p = fract(p * vec2(0.1031, 0.1030));
    p += dot(p, p.yx + 33.33);
    return fract((p.x + p.y) * p.x * 7.13 + p.y);
}

float layerNoise(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(layerHash(i), layerHash(i + vec2(1, 0)), f.x),
               mix(layerHash(i + vec2(0, 1)), layerHash(i + vec2(1, 1)), f.x), f.y);
}

// How far the soil profile is dug out: 0 = untouched grass, 1 = bare rock.
float ErosionExposure(float deltaMeters, vec2 xzMeters)
{
    float lowered = max(-deltaMeters, 0.0) * u_ShowErosion / max(u_RockDepth, 1e-4);
    float n = layerNoise(xzMeters * 0.045) * 0.6 + layerNoise(xzMeters * 0.21) * 0.4;
    return clamp(lowered * (0.65 + 0.7 * n), 0.0, 1.5);
}

// Weights of the five layers. `tanSlope` is the true slope (exaggeration removed).
void LayerWeights(float tanSlope, float deltaMeters, vec2 xzMeters, out float w[5])
{
    float n  = layerNoise(xzMeters * 0.012) * 0.6 + layerNoise(xzMeters * 0.07) * 0.4; // irregular borders
    float s  = tanSlope * (0.75 + 0.5 * n);
    float e  = ErosionExposure(deltaMeters, xzMeters);

    // Natural exposure from slope, then erosion digs deeper. Rock that is already bare stays rock.
    float bare = max(smoothstep(0.34, 0.85, s), 0.0);
    float x    = max(bare, e) + 0.35 * min(bare, e);
    // dry patches of soil in otherwise flat grass
    x = max(x, 0.22 * smoothstep(0.66, 0.82, n));

    float grass  = 1.0 - smoothstep(0.10, 0.28, x);
    float rock   = smoothstep(0.50, 0.80, x);
    float gravel = smoothstep(0.28, 0.48, x) * (1.0 - rock);
    float soil   = max(1.0 - grass - rock - gravel, 0.0);

    float raised   = max(deltaMeters, 0.0) * u_ShowErosion / max(u_SedimentDepth, 1e-4);
    float sediment = smoothstep(0.25, 1.0, raised * (0.7 + 0.6 * n));
    w[0] = grass  * (1.0 - sediment);
    w[1] = soil   * (1.0 - sediment);
    w[2] = gravel * (1.0 - sediment);
    w[3] = rock   * (1.0 - sediment);
    w[4] = sediment;
}
