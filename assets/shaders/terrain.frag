const int NUM_CASCADES = 4;

in vec3  v_Normal;
in vec3  v_WorldPos;
in vec2  v_UV;
in mat3  v_TBN;
in float v_ViewDepth;
in vec4  v_TerrainData; // x=materialZone, y=mountainMask, z=grassSuitable, w=treeSuitable
in float v_RockSuitability;
in float v_ErosionDelta; // + deposition, - erosion (source height units)

layout(std140) uniform Camera {
    mat4 view;
    mat4 projection;
    mat4 viewProj;
    vec3 cameraPos;
    float _pad0;
};

#include "light_block.glsl"
#include "pbr_helpers.glsl"
#include "terrain_layers.glsl"

const int DEBUG_OFF           = 0;
const int DEBUG_HEIGHTMAP     = 1;
const int DEBUG_SLOPE         = 2;
const int DEBUG_NORMALS       = 3;
const int DEBUG_MATERIAL_ZONE = 4;
const int DEBUG_MOUNTAIN_MASK = 5;
const int DEBUG_GRASS_MASK    = 6;
const int DEBUG_TREE_MASK     = 7;
const int DEBUG_ROCK_MASK     = 8;
const int DEBUG_EROSION       = 9;

uniform int u_DebugView = DEBUG_OFF;

// Erosion / deposition overlay. u_ErosionOverlay = 0 disables it; otherwise it
// is the blend strength of the diverging colour map over the terrain albedo.
// |v_ErosionDelta| >= u_ErosionRange is shown at full colour.
uniform float u_ErosionOverlay = 0.0;
uniform float u_ErosionRange   = 1.0;

// Optional user texture on the terrain (bound through MaterialInstance as the albedo map; sRGB texture, so the
// sample is already linear). u_TerrainTextureMix = 0 disables it.
//   mode 0: drape one image over the whole terrain (v_UV, image row 0 = grid row z = 0)
//   mode 1: repeat the image as tiles, u_TerrainTextureTiling world units per tile
uniform sampler2D u_AlbedoMap;
uniform float u_TerrainTextureMix    = 0.0;
uniform int   u_TerrainTextureMode   = 0;
uniform float u_TerrainTextureTiling = 16.0;

// Realistic ground: layered materials (TerrainSurfaceLayers) instead of the colour palette.
uniform int   u_RealisticMaterials = 0;
uniform sampler2DArray u_LayerAlbedo; // rgb = colour, a = height
uniform sampler2DArray u_LayerDetail; // rg = normal, b = roughness, a = ao
uniform float u_LayerTileMeters = 3.0; // size of one texture tile right in front of the camera
uniform int   u_ShowLowering    = 1;   // overlay: mark lowered ground in red
uniform int   u_ShowDeposition  = 1;   // overlay: also mark raised ground in blue

uniform sampler2DArray u_CascadeShadowMaps;
uniform mat4  u_CascadeViewProj[NUM_CASCADES];
uniform float u_CascadeSplits[NUM_CASCADES];
uniform int   u_PCFRadius          = 1;
uniform int   u_ReceiveShadow      = 1;
uniform float u_MaxShadowOcclusion = 0.75;

uniform samplerCube u_IrradianceMap;
uniform samplerCube u_PrefilteredMap;
uniform sampler2D   u_BRDFLUT;
uniform bool  u_HasIBL            = false;
uniform bool  u_HasIrradianceMap  = false;
uniform bool  u_HasPrefilteredMap = false;
uniform bool  u_HasBRDFLUT        = false;
uniform float u_IBLIntensity      = 1.0;
uniform float u_PrefilteredMaxMip = 0.0;
uniform float u_AmbientFloorStrength = 0.18;

// Zone PBR scalars — roughness/metallic only; albedo comes from TerrainPalette.
uniform float u_ZoneRoughness[7];
uniform float u_ZoneMetallic[7];

uniform float u_HeightScale = 80.0;

// Atmosphere
uniform float u_FogDensity = 0.0015;
uniform vec3  u_FogColor   = vec3(0.58, 0.65, 0.78);

out vec4 FragColor;

// ─── Cascade shadow ───────────────────────────────────────────────────────────

int SelectCascade(float viewDepth)
{
    for (int i = 0; i < NUM_CASCADES; ++i)
        if (viewDepth < u_CascadeSplits[i]) return i;
    return NUM_CASCADES - 1;
}

float SampleCascade(int cascade, vec3 worldPos, vec3 normal, float bias)
{
    float nos   = u_Directional.normalBias * (1.0 + float(cascade) * 0.5);
    vec4 lsPos  = u_CascadeViewProj[cascade] * vec4(worldPos + normal * nos, 1.0);
    vec3 proj   = lsPos.xyz / lsPos.w * 0.5 + 0.5;

    if (proj.z > 1.0 || proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0)
        return -1.0;

    vec2 texelSize = 1.0 / vec2(textureSize(u_CascadeShadowMaps, 0).xy);
    int radius = clamp(u_PCFRadius, 0, 4);
    if (radius == 0)
    {
        float d = texture(u_CascadeShadowMaps, vec3(proj.xy, float(cascade))).r;
        return (proj.z - bias) > d ? 1.0 : 0.0;
    }
    float shadow = 0.0, samples = 0.0;
    for (int x = -radius; x <= radius; ++x)
        for (int y = -radius; y <= radius; ++y)
        {
            float pcfD = texture(u_CascadeShadowMaps, vec3(proj.xy + vec2(x,y)*texelSize, float(cascade))).r;
            shadow += (proj.z - bias) > pcfD ? 1.0 : 0.0;
            samples += 1.0;
        }
    return shadow / samples;
}

float CascadeBias(int cascade, float slope)
{
    float base = u_Directional.depthBias;
    return max(base * u_Directional.slopeBias * slope, base * 0.3) * (1.0 + float(cascade) * 0.75);
}

const float CASCADE_EDGE_BLEND_START = 0.65;
const float CASCADE_BLEND_FRACTION   = 0.85;

float CascadeEdgeBlend(int cascade, vec3 worldPos, vec3 normal)
{
    float nos  = u_Directional.normalBias * (1.0 + float(cascade) * 0.5);
    vec4 lsPos = u_CascadeViewProj[cascade] * vec4(worldPos + normal * nos, 1.0);
    vec3 ndc   = lsPos.xyz / lsPos.w;
    float maxC = max(max(abs(ndc.x), abs(ndc.y)), abs(ndc.z));
    return clamp((maxC - CASCADE_EDGE_BLEND_START) / max(1.0 - CASCADE_EDGE_BLEND_START, 0.0001), 0.0, 1.0);
}

float CalculateShadow(vec3 worldPos, vec3 normal, vec3 lightDir, float viewDepth)
{
    int cascade  = SelectCascade(viewDepth);
    float slope  = 1.0 - max(dot(normal, lightDir), 0.0);
    float shadow = SampleCascade(cascade, worldPos, normal, CascadeBias(cascade, slope));
    if (shadow < 0.0)
    {
        for (int i = cascade + 1; i < NUM_CASCADES; ++i)
        {
            shadow = SampleCascade(i, worldPos, normal, CascadeBias(i, slope));
            if (shadow >= 0.0) break;
        }
        if (shadow < 0.0) return 0.0;
    }
    if (cascade < NUM_CASCADES - 1)
    {
        float ef         = CascadeEdgeBlend(cascade, worldPos, normal);
        float splitNear  = (cascade == 0) ? 0.0 : u_CascadeSplits[cascade - 1];
        float splitFar   = u_CascadeSplits[cascade];
        float blendStart = mix(splitFar, splitNear, CASCADE_BLEND_FRACTION);
        float df = clamp((viewDepth - blendStart) / max(splitFar - blendStart, 0.0001), 0.0, 1.0);
        float t  = max(ef, df); t = t * t * (3.0 - 2.0 * t);
        if (t > 0.0)
        {
            float ns = SampleCascade(cascade + 1, worldPos, normal, CascadeBias(cascade + 1, slope));
            if (ns >= 0.0) shadow = mix(shadow, ns, t);
        }
    }
    return shadow;
}

// ─── Attenuation ─────────────────────────────────────────────────────────────

float DistanceAttenuation(float radius, float c, float l, float q, float d)
{
    if (d >= radius) return 0.0;
    float phys = 1.0 / max(c + l * d + q * d * d, 0.0001);
    float norm = 1.0 - (d / radius);
    return phys * norm * norm;
}

// ─── PBR ─────────────────────────────────────────────────────────────────────

vec3 FresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness)
{
    return F0 + (max(vec3(1.0 - roughness), F0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 CalculatePBRLight(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, vec3 F0, float roughness, float metallic)
{
    vec3  H     = normalize(V + L);
    float NdotV = max(dot(N, V), 0.0);
    float NdotL = max(dot(N, L), 0.0);
    if (NdotV <= 0.0 || NdotL <= 0.0) return vec3(0.0);

    float D = DistributionGGX(N, H, roughness);
    float G = GeometrySmith(N, V, L, roughness);
    vec3  F = FresnelSchlick(max(dot(H, V), 0.0), F0);

    vec3 specular = (D * G * F) / max(4.0 * NdotV * NdotL, 0.0001);
    vec3 kD       = (vec3(1.0) - F) * (1.0 - metallic);
    return (kD * albedo / PI + specular) * radiance * NdotL;
}

// ─── Zone PBR params ─────────────────────────────────────────────────────────

void ZoneWeights(float zoneF, out int zA, out int zB, out float t)
{
    zA = clamp(int(floor(zoneF)), 0, 6);
    zB = clamp(int(ceil(zoneF)),  0, 6);
    t  = fract(zoneF);
    t  = t * t * (3.0 - 2.0 * t);
}

float TerrainRoughness(float zoneF)
{
    int a, b; float t; ZoneWeights(zoneF, a, b, t);
    return mix(u_ZoneRoughness[a], u_ZoneRoughness[b], t);
}

float TerrainMetallic(float zoneF)
{
    int a, b; float t; ZoneWeights(zoneF, a, b, t);
    return mix(u_ZoneMetallic[a], u_ZoneMetallic[b], t);
}

// ─── Noise ───────────────────────────────────────────────────────────────────

float hash21(vec2 p)
{
    p  = fract(p * vec2(127.1, 311.7));
    p += dot(p, p + 19.19);
    return fract(p.x * p.y);
}

float valueNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    f      = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash21(i),             hash21(i + vec2(1.0, 0.0)), f.x),
               mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), f.x), f.y);
}

// ─── Terrain palette ─────────────────────────────────────────────────────────
// All zone transitions are perturbed by ±0.03 low-frequency world-space noise
// so boundaries never appear as clean horizontal contour lines.

vec3 TerrainPalette(float h01, float slope, vec3 worldPos, vec3 N, vec3 V)
{
    vec2  xz        = worldPos.xz;
    // nBoundary offsets every smoothstep threshold — breaks zone contour lines.
    float nBoundary = (valueNoise(xz * 0.012) - 0.5) * 0.06;
    float nForest   =  valueNoise(xz * 0.022);   // 0..1, breaks canopy uniformity
    float nGrass    =  valueNoise(xz * 0.018);   // 0..1, grass micro-variation

    float hN = h01 + nBoundary;  // noise-perturbed height for all threshold lookups

    // ── DeepWater: depth cue, near-surface slightly lighter ───────────────────
    vec3 colDeep = mix(vec3(0.010, 0.030, 0.155),
                       vec3(0.022, 0.080, 0.255),
                       smoothstep(0.000, 0.025, h01));

    // ── ShallowWater: bright teal, sand bleed in shallowest areas, Fresnel ────
    float fresnel    = pow(clamp(1.0 - dot(N, V), 0.0, 1.0), 4.0);
    vec3 shallowBase = mix(vec3(0.52, 0.50, 0.34),
                           vec3(0.038, 0.210, 0.420),
                           smoothstep(0.025, 0.085, h01));
    vec3 colShallow  = mix(shallowBase, vec3(0.72, 0.88, 0.95), fresnel * 0.26);

    // ── Sand: pale ash / dry riverbed, slope drives warm–cool shift ───────────
    vec3 colSand = mix(vec3(0.74, 0.70, 0.60),   // flat: cooler ash
                       vec3(0.72, 0.60, 0.41),    // angled: warmer earth
                       smoothstep(0.04, 0.26, slope));

    // ── Grass: lush sheltered → dry yellowed on high/exposed ground ───────────
    float dryness = clamp(
          smoothstep(0.14, 0.52, h01)
        + smoothstep(0.09, 0.26, slope) * 0.45
        + (nGrass - 0.5) * 0.18,
        0.0, 1.0);
    vec3 colGrass = mix(vec3(0.10, 0.36, 0.06),   // lush deep green
                        vec3(0.42, 0.46, 0.14),    // dry yellowed
                        dryness);

    // ── Forest: dark blue-green; noise breaks canopy into patches ─────────────
    vec3 colForest = mix(vec3(0.038, 0.150, 0.058),
                         vec3(0.062, 0.230, 0.090),
                         nForest * 0.55);

    // ── Rock: dark flat base → warm lighter tone on steep angled faces ─────────
    vec3 rockBase = mix(vec3(0.265, 0.235, 0.205),   // lower: iron-stained
                        vec3(0.310, 0.270, 0.235),    // higher: paler granite
                        smoothstep(0.55, 0.84, h01));
    vec3 colRock  = mix(rockBase,
                        vec3(0.500, 0.440, 0.355),    // steep: warm buff
                        smoothstep(0.18, 0.68, slope));

    // ── Snow: cool blue-tint on flat, warm cream on steep; fades to rock cream ─
    vec3 snowBase = mix(vec3(0.78, 0.84, 0.96),       // flat: cool blue tint
                        vec3(0.82, 0.80, 0.76),        // steep: warm cream
                        smoothstep(0.10, 0.42, slope));
    // Lower snow/rock boundary: blend toward cream where snow meets rock
    float snowRockEdge = 1.0 - smoothstep(0.80, 0.92, h01);
    vec3 colSnow = mix(snowBase, vec3(0.86, 0.82, 0.74), snowRockEdge * 0.38);

    // ── Smooth zone weights — hN perturbs every transition ────────────────────
    float wDeep    = 1.0 - smoothstep(0.010, 0.040, hN);

    float wShallow = smoothstep(0.010, 0.050, hN)
                   * (1.0 - smoothstep(0.050, 0.095, hN));

    float wSand    = smoothstep(0.050, 0.110, hN)
                   * (1.0 - smoothstep(0.110, 0.180, hN))
                   * (1.0 - smoothstep(0.05, 0.25, slope));

    float wGrass   = smoothstep(0.075, 0.130, hN)
                   * (1.0 - smoothstep(0.480, 0.620, hN))
                   * (1.0 - smoothstep(0.15, 0.38, slope));

    float wForest  = smoothstep(0.180, 0.300, hN)
                   * (1.0 - smoothstep(0.540, 0.720, hN))
                   * (1.0 - smoothstep(0.21, 0.52, slope));

    float wRock    = max(smoothstep(0.42, 0.66, slope),
                         smoothstep(0.54, 0.86, hN));

    float wSnow    = smoothstep(0.850, 0.960, hN)
                   * (1.0 - smoothstep(0.23, 0.44, slope));

    float wTotal = wDeep + wShallow + wSand + wGrass + wForest + wRock + wSnow;

    // Fill gaps between independently-gated bands. Without this, some grass↔rock
    // transition pixels can have almost zero total weight and normalize to black.
    float wFiller = max(0.0, 1.0 - wTotal);
    vec3 colFiller = mix(colGrass, colRock,
                         clamp(smoothstep(0.28, 0.52, slope) +
                               smoothstep(0.52, 0.76, hN), 0.0, 1.0));

    wTotal = max(wTotal + wFiller, 0.001);

    return (colDeep    * wDeep
          + colShallow * wShallow
          + colSand    * wSand
          + colGrass   * wGrass
          + colForest  * wForest
          + colRock    * wRock
          + colSnow    * wSnow
          + colFiller  * wFiller) / wTotal;
}

// ─── Erosion colour map ──────────────────────────────────────────────────────
// Red = terrain lowered (erosion), blue = terrain raised (deposition).
// Returns the colour in rgb and the blend weight (0 = unchanged) in a.
vec4 ErosionColor(float delta)
{
    float t = clamp(delta / max(u_ErosionRange, 1e-6), -1.0, 1.0);
    vec3 eroded    = vec3(0.80, 0.08, 0.04);
    vec3 deposited = vec3(0.05, 0.25, 0.85);
    return vec4(t < 0.0 ? eroded : deposited, pow(abs(t), 0.6));
}

// ─── Layered ground materials ────────────────────────────────────────────────

struct LayerSample { vec4 albedo; vec4 detail; };

// One projection plane. The tile grows with the distance, so the ground shows recognisable material both from a
// person's eye height and from a kilometre above; `blend` fades to the next tile size (second fetch only then).
// The mip level is explicit: cheaper than textureGrad and valid inside non-uniform branches.
LayerSample SamplePlane(int layer, vec2 p, float footprint, float tile, float blend)
{
    float layerF = float(layer);
    if (layer == LAYER_ROCK)
        tile *= 2.3; // rock has large features; a bigger tile repeats less visibly
    float lod = log2(max(footprint / tile * float(textureSize(u_LayerAlbedo, 0).x), 1.0));
    LayerSample s;
    if (blend < 0.99)
    {
        vec3 uv = vec3(p / tile, layerF);
        s.albedo = textureLod(u_LayerAlbedo, uv, lod);
        s.detail = textureLod(u_LayerDetail, uv, lod);
    }
    if (blend > 0.01)
    {
        vec3 uv = vec3(p / (tile * 2.0) + 0.37, layerF);
        lod = max(lod - 1.0, 0.0);
        vec4 albedo = textureLod(u_LayerAlbedo, uv, lod);
        vec4 detail = textureLod(u_LayerDetail, uv, lod);
        float k = blend < 0.99 ? blend : 1.0;
        s.albedo = k < 1.0 ? mix(s.albedo, albedo, k) : albedo;
        s.detail = k < 1.0 ? mix(s.detail, detail, k) : detail;
    }
    // Image rows run along +v, the green channel points against it.
    s.detail.xy = (s.detail.xy * 2.0 - 1.0) * vec2(1.0, -1.0);
    return s;
}

struct Ground { vec3 albedo; vec3 normal; float roughness; float ao; };

// Adds one layer. Weighting by the texture height lets stones stick out of the soil instead of fading into it.
void AddLayer(int layer, float w, vec3 p, vec3 tri, float footprint, float tile, float blend,
              inout vec4 albedo, inout vec2 surface, inout vec3 bump)
{
    if (w < 0.02) return;
    vec4 a = vec4(0.0);
    vec2 s = vec2(0.0);
    vec3 b = vec3(0.0);
    if (tri.y > 0.0)
    {
        LayerSample l = SamplePlane(layer, p.xz, footprint, tile, blend);
        a += l.albedo * tri.y; s += l.detail.zw * tri.y; b += vec3(l.detail.x, 0.0, l.detail.y) * tri.y;
    }
    if (tri.x > 0.0)
    {
        LayerSample l = SamplePlane(layer, p.zy, footprint, tile, blend);
        a += l.albedo * tri.x; s += l.detail.zw * tri.x; b += vec3(0.0, l.detail.y, l.detail.x) * tri.x;
    }
    if (tri.z > 0.0)
    {
        LayerSample l = SamplePlane(layer, p.xy, footprint, tile, blend);
        a += l.albedo * tri.z; s += l.detail.zw * tri.z; b += vec3(l.detail.x, l.detail.y, 0.0) * tri.z;
    }
    float k = w * w * exp2(6.0 * a.a);
    albedo += vec4(a.rgb, 1.0) * k;
    surface += s * k;
    bump += b * k;
}

Ground LayeredGround(vec3 worldPos, vec3 N, float deltaMeters)
{
    vec2  xzMeters = worldPos.xz / u_UnitsPerMeter;
    float tanSlope = length(N.xz) / max(N.y, 0.05) / u_VerticalExaggeration;
    float w[5];
    LayerWeights(tanSlope, deltaMeters, xzMeters, w);

    // Pixel size on the ground, halfway between the short and the long axis (sharper than plain isotropic mips).
    vec3  dpx = dFdx(worldPos), dpy = dFdy(worldPos);
    float lx = length(dpx), ly = length(dpy);
    float footprint = sqrt(min(lx, ly) * max(lx, ly));
    float dist = length(cameraPos - worldPos);
    float minTile = u_LayerTileMeters * u_UnitsPerMeter;
    float level = log2(max(dist * 0.075, minTile) / minTile);
    float octave = floor(level);
    float blend = smoothstep(0.35, 0.65, level - octave);
    float tile = minTile * exp2(octave);

    // Steep rock and gravel are textured from the side as well, otherwise the texture smears down the cliff.
    const vec3 FLAT = vec3(0.0, 1.0, 0.0);
    vec3 tri = abs(N);
    tri = max(tri * tri * tri - 0.12, 0.0);
    tri /= max(tri.x + tri.y + tri.z, 1e-4);

    vec4 albedo = vec4(0.0);
    vec2 surface = vec2(0.0);
    vec3 bump = vec3(0.0);
    AddLayer(LAYER_GRASS,    w[0], worldPos, FLAT, footprint, tile, blend, albedo, surface, bump);
    AddLayer(LAYER_SOIL,     w[1], worldPos, FLAT, footprint, tile, blend, albedo, surface, bump);
    AddLayer(LAYER_GRAVEL,   w[2], worldPos, tri,  footprint, tile, blend, albedo, surface, bump);
    AddLayer(LAYER_ROCK,     w[3], worldPos, tri,  footprint, tile, blend, albedo, surface, bump);
    AddLayer(LAYER_SEDIMENT, w[4], worldPos, FLAT, footprint, tile, blend, albedo, surface, bump);
    float norm = 1.0 / max(albedo.a, 1e-5);

    Ground g;
    g.albedo = albedo.rgb * norm;
    g.roughness = surface.x * norm;
    g.ao = surface.y * norm;
    g.normal = normalize(N + bump * norm);

    // Large-scale tone variation breaks up whatever repetition is left.
    float macro = layerNoise(xzMeters * 0.0035) * 0.6 + layerNoise(xzMeters * 0.03) * 0.4;
    g.albedo *= mix(0.78, 1.22, macro);
    g.albedo *= mix(vec3(1.0), vec3(1.22, 1.06, 0.72), w[0] * smoothstep(0.45, 0.75, macro) * 0.6);
    return g;
}

// ─── Main ────────────────────────────────────────────────────────────────────

void main()
{
    float zoneF    = v_TerrainData.x;
    float mountMask = v_TerrainData.y;
    float grassM   = v_TerrainData.z;
    float treeM    = v_TerrainData.w;
    float rockM    = v_RockSuitability;

    vec3  nrm   = normalize(v_Normal);
    float slope = clamp(1.0 - nrm.y, 0.0, 1.0);
    float h01   = clamp(v_WorldPos.y / max(u_HeightScale, 0.0001), 0.0, 1.0);

    // ── Debug views ──────────────────────────────────────────────────────────
    if (u_DebugView == DEBUG_HEIGHTMAP)  { FragColor = vec4(vec3(h01), 1.0); return; }
    if (u_DebugView == DEBUG_NORMALS)    { FragColor = vec4(nrm * 0.5 + 0.5, 1.0); return; }
    if (u_DebugView == DEBUG_SLOPE)      { FragColor = vec4(vec3(slope), 1.0); return; }
    if (u_DebugView == DEBUG_MOUNTAIN_MASK) { FragColor = vec4(vec3(mountMask), 1.0); return; }
    if (u_DebugView == DEBUG_GRASS_MASK)    { FragColor = vec4(vec3(grassM), 1.0); return; }
    if (u_DebugView == DEBUG_TREE_MASK)     { FragColor = vec4(vec3(treeM), 1.0); return; }

    if (u_DebugView == DEBUG_MATERIAL_ZONE)
    {
        const vec3 zoneColors[7] = vec3[7](
            vec3(0.00, 0.05, 0.35), vec3(0.00, 0.40, 0.55), vec3(0.87, 0.77, 0.54),
            vec3(0.35, 0.75, 0.15), vec3(0.08, 0.38, 0.08), vec3(0.48, 0.44, 0.40),
            vec3(0.93, 0.95, 0.97));
        int a, b; float t; ZoneWeights(zoneF, a, b, t);
        FragColor = vec4(mix(zoneColors[a], zoneColors[b], t), 1.0);
        return;
    }
    if (u_DebugView == DEBUG_ROCK_MASK)
    {
        FragColor = vec4(vec3(clamp(rockM, 0.0, 1.0)), 1.0);
        return;
    }
    if (u_DebugView == DEBUG_EROSION)
    {
        vec4 e = ErosionColor(v_ErosionDelta);
        FragColor = vec4(mix(vec3(0.92), e.rgb, e.a), 1.0);
        return;
    }

    vec3 N = nrm;
    vec3 V = normalize(cameraPos - v_WorldPos);

    // ── Material ──────────────────────────────────────────────────────────────
    Ground ground = Ground(vec3(0.0), N, 1.0, 1.0);
    vec3  albedo;
    if (u_RealisticMaterials != 0)
    {
        ground = LayeredGround(v_WorldPos, N, v_ErosionDelta);
        albedo = ground.albedo;
    }
    else
        albedo = TerrainPalette(h01, slope, v_WorldPos, N, V);
    if (u_TerrainTextureMix > 0.0)
    {
        vec2 tuv = (u_TerrainTextureMode == 1) ? v_WorldPos.xz / max(u_TerrainTextureTiling, 1e-4) : v_UV;
        albedo = mix(albedo, texture(u_AlbedoMap, tuv).rgb, clamp(u_TerrainTextureMix, 0.0, 1.0));
    }
    if (u_ErosionOverlay > 0.0)
    {
        vec4 e = ErosionColor(v_ErosionDelta);
        // Realistic view: leave millimetre changes on intact grass unmarked, so red means visibly eroded ground.
        if (u_RealisticMaterials != 0)
            e.a = smoothstep(0.08, 0.55, abs(v_ErosionDelta) / max(u_ErosionRange, 1e-6));
        if ((v_ErosionDelta > 0.0 ? u_ShowDeposition : u_ShowLowering) == 0)
            e.a = 0.0;
        // On textured ground the colour tints the material, so the exposed rock stays recognisable.
        vec3 tint = u_RealisticMaterials != 0
                  ? e.rgb * (0.10 + 1.7 * dot(albedo, vec3(0.2126, 0.7152, 0.0722)))
                  : e.rgb;
        albedo = mix(albedo, tint, clamp(e.a * u_ErosionOverlay, 0.0, 1.0));
    }
    float roughness = TerrainRoughness(zoneF);
    float metallic  = TerrainMetallic(zoneF);
    float ao        = 1.0;
    if (u_RealisticMaterials != 0)
    {
        N         = ground.normal;
        // Bumps facing away from the camera would turn black (Fresnel leaves no diffuse light at grazing angles).
        float facing = dot(N, V);
        if (facing < 0.25)
            N = normalize(N + V * (0.25 - facing));
        roughness = clamp(ground.roughness, 0.35, 1.0);
        metallic  = 0.0;
        ao        = ground.ao;
    }

    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    // ── IBL ──────────────────────────────────────────────────────────────────
    float NdotV  = max(dot(N, V), 0.0);
    vec3 kS_ibl  = FresnelSchlickRoughness(NdotV, F0, roughness);
    vec3 kD_ibl  = (vec3(1.0) - kS_ibl) * (1.0 - metallic);

    vec3 iblDiffuse  = vec3(0.0);
    vec3 iblSpecular = vec3(0.0);
    if (u_HasIBL && u_HasIrradianceMap)
    {
        vec3 irradiance = texture(u_IrradianceMap, N).rgb;
        iblDiffuse = kD_ibl * irradiance * albedo * ao * max(u_IBLIntensity, 0.0);
    }
    if (u_HasIBL && u_HasPrefilteredMap && u_HasBRDFLUT)
    {
        vec3  R        = reflect(-V, N);
        vec3  prefilt  = textureLod(
            u_PrefilteredMap,
            R,
            roughness * max(u_PrefilteredMaxMip, 0.0)).rgb;
        vec2  brdf     = texture(u_BRDFLUT, vec2(NdotV, roughness)).rg;
        iblSpecular    = prefilt * (kS_ibl * brdf.x + brdf.y) * ao * max(u_IBLIntensity, 0.0);
    }

    // ── Ambient ───────────────────────────────────────────────────────────────
    vec3 kS_dir = FresnelSchlick(NdotV, F0);
    vec3 kD_dir = (vec3(1.0) - kS_dir) * (1.0 - metallic);

    vec3 sceneAmbient = kD_dir * albedo * u_AmbientColor * u_AmbientIntensity * ao;
    vec3 ambient = (u_HasIBL && (u_HasIrradianceMap || (u_HasPrefilteredMap && u_HasBRDFLUT)))
                 ? (iblDiffuse + iblSpecular)
                 : sceneAmbient;
    vec3 ambientFloor = kD_dir * albedo * vec3(max(u_AmbientFloorStrength, 0.0)) * ao;
    ambient = max(ambient, ambientFloor);

    // ── Direct lights ─────────────────────────────────────────────────────────
    vec3 Lo = vec3(0.0);

    if (u_HasDirectional != 0 && u_Directional.enabled != 0u)
    {
        vec3 L        = normalize(-u_Directional.direction);
        vec3 radiance = u_Directional.color * u_Directional.intensity;
        Lo += CalculatePBRLight(N, V, L, radiance, albedo, F0, roughness, metallic);
        if (u_ReceiveShadow != 0)
        {
            float shadow = CalculateShadow(v_WorldPos, nrm, L, v_ViewDepth);
            Lo *= (1.0 - min(shadow, clamp(u_MaxShadowOcclusion, 0.0, 1.0)));
        }
    }

    int ptCount = clamp(u_NumPointLights, 0, 16);
    for (int i = 0; i < ptCount; ++i)
    {
        GpuPointLight light = u_PointLights[i];
        if (light.enabled == 0u) continue;
        vec3  toL   = light.position - v_WorldPos;
        float d     = length(toL);
        if (d <= 0.0001) continue;
        float atten = DistanceAttenuation(light.radius, light.attnConstant, light.attnLinear, light.attnQuadratic, d);
        if (atten <= 0.0) continue;
        Lo += CalculatePBRLight(N, V, toL / d, light.color * light.intensity * atten, albedo, F0, roughness, metallic);
    }

    int spotCount = clamp(u_NumSpotLights, 0, 8);
    for (int i = 0; i < spotCount; ++i)
    {
        GpuSpotLight light = u_SpotLights[i];
        if (light.enabled == 0u) continue;
        vec3  toL   = light.position - v_WorldPos;
        float d     = length(toL);
        if (d <= 0.0001) continue;
        float atten = DistanceAttenuation(light.radius, light.attnConstant, light.attnLinear, light.attnQuadratic, d);
        if (atten <= 0.0) continue;
        vec3  spotDir  = normalize(light.direction);
        float cosTheta = dot(spotDir, normalize(v_WorldPos - light.position));
        if (cosTheta <= light.outerCos) continue;
        float cone    = smoothstep(light.outerCos, light.innerCos, cosTheta);
        Lo += CalculatePBRLight(N, V, toL / d, light.color * light.intensity * atten * cone, albedo, F0, roughness, metallic);
    }

    // ── Atmosphere: exponential distance fog ──────────────────────────────────
    vec3  lit       = ambient + Lo;
    float fogDist   = length(v_WorldPos - cameraPos);
    float fogFactor = clamp(1.0 - exp(-fogDist * u_FogDensity), 0.0, 1.0);

    FragColor = vec4(mix(lit, u_FogColor, fogFactor), 1.0);
}
