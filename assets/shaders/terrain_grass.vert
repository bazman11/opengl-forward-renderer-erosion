// Grass blades without vertex buffers: instance id -> cell of a grid that follows the camera, vertex id -> blade.
layout(std140) uniform Camera { mat4 view; mat4 projection; mat4 viewProj; vec3 cameraPos; float _pad0; };
#include "terrain_layers.glsl"

uniform sampler2DArray u_LayerAlbedo;
uniform sampler2D u_Ground;       // world height, height change [m], water depth [m], sun visibility
uniform vec2  u_WorldSize;
uniform int   u_Side;             // blades per grid side
uniform float u_Spacing;          // [m]
uniform float u_InnerRadius;      // [m] area already covered by the denser ring
uniform float u_MinWaterDepth;
uniform float u_Time;

out vec3 v_Color;
out vec3 v_Normal;
out vec3 v_WorldPos;
out float v_Tip;
out float v_Sun;

vec4 Ground(vec2 xz, out vec2 gradient)
{
    vec2 last = vec2(textureSize(u_Ground, 0) - 1);
    vec2 cell = u_WorldSize / last;
    vec2 g = clamp((xz / u_WorldSize + 0.5) * last, vec2(0.0), last - 1e-3);
    ivec2 i = ivec2(g);
    vec2 t = g - vec2(i);
    vec4 a = texelFetch(u_Ground, i, 0),               b = texelFetch(u_Ground, i + ivec2(1, 0), 0);
    vec4 c = texelFetch(u_Ground, i + ivec2(0, 1), 0), d = texelFetch(u_Ground, i + ivec2(1, 1), 0);
    // Same triangles as the terrain mesh, so blades stand exactly on the surface.
    if (t.x + t.y <= 1.0)
    {
        gradient = vec2(b.x - a.x, c.x - a.x) / cell;
        return a + (b - a) * t.x + (c - a) * t.y;
    }
    gradient = vec2(d.x - c.x, d.x - b.x) / cell;
    return d + (c - d) * (1.0 - t.x) + (b - d) * (1.0 - t.y);
}

void main()
{
    v_Color = vec3(0.0); v_Normal = vec3(0.0, 1.0, 0.0); v_WorldPos = vec3(0.0); v_Tip = 0.0; v_Sun = 1.0;
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // outside the clip volume unless the blade is kept

    vec2 camMeters = cameraPos.xz / u_UnitsPerMeter;
    vec2 cell = floor(camMeters / u_Spacing) + vec2(gl_InstanceID % u_Side, gl_InstanceID / u_Side) - float(u_Side / 2);
    vec2 key = mod(cell, 4096.0);
    float r0 = layerHash(key), r1 = layerHash(key + 17.3), r2 = layerHash(key + 41.9), r3 = layerHash(key + 73.1);
    vec2 meters = (cell + vec2(r0, r1)) * u_Spacing;
    vec2 xz = meters * u_UnitsPerMeter;
    if (any(greaterThan(abs(xz), u_WorldSize * 0.5))) return;

    float outer = 0.5 * float(u_Side) * u_Spacing;
    float dist = length(meters - camMeters);
    if (dist < u_InnerRadius || dist > outer * (0.80 + 0.2 * r2)) return;

    vec2 gradient;
    vec4 ground = Ground(xz, gradient);
    if (ground.z > u_MinWaterDepth) return;
    float tanSlope = length(gradient) / u_VerticalExaggeration;
    float w[5];
    LayerWeights(tanSlope, ground.y, meters, w);
    float cover = w[LAYER_GRASS] + 0.12 * w[LAYER_SOIL];
    if (cover < 0.08 + 0.85 * r3) return;

    // Blade shape: 3 segments, bending towards the tip.
    int row = gl_VertexID / 2;
    float along = gl_VertexID == 6 ? 1.0 : float(row) / 3.0;
    float side = gl_VertexID == 6 ? 0.0 : (gl_VertexID % 2 == 0 ? -1.0 : 1.0);
    float clump = layerNoise(meters * 0.55);
    float height = mix(0.10, 0.34, clump) * (0.6 + 0.7 * r2) * (0.55 + 0.45 * cover);
    float width = clamp(u_Spacing * 0.12, 0.0045, 0.05) * (1.0 - 0.75 * along * along);
    height *= 1.0 + min(u_Spacing * 0.25, 0.25);

    float angle = 6.2831 * r2;
    vec2 facing = vec2(cos(angle), sin(angle));
    vec2 acrossDir = vec2(-facing.y, facing.x);
    float wind = sin(u_Time * 1.7 + meters.x * 0.35 + meters.y * 0.22) * 0.5 + sin(u_Time * 3.9 + r0 * 6.28) * 0.18;
    vec2 bend = facing * (0.25 + 0.55 * r1) + vec2(0.8, 0.5) * wind * 0.35;

    vec2 offset = acrossDir * side * width + bend * along * along * height * 0.6;
    float rise = along * height * (1.0 - 0.18 * along * dot(bend, bend));
    vec3 pos = vec3(xz.x + offset.x * u_UnitsPerMeter,
                    ground.x + rise * u_UnitsPerMeter * u_VerticalExaggeration,
                    xz.y + offset.y * u_UnitsPerMeter);

    vec3 groundNormal = normalize(vec3(-gradient.x, 1.0, -gradient.y));
    v_Normal = normalize(groundNormal * 1.4 + vec3(facing.x, 0.25, facing.y) * 0.55);
    // Average colour of the grass texture keeps the blades consistent with the ground below them.
    vec3 base = textureLod(u_LayerAlbedo, vec3(0.5, 0.5, float(LAYER_GRASS)), 20.0).rgb;
    vec3 fresh = base * vec3(1.05, 1.35, 0.70), dry = base * vec3(1.70, 1.45, 0.85);
    v_Color = mix(fresh, dry, smoothstep(0.35, 0.95, 0.55 * r3 + 0.45 * layerNoise(meters * 0.08))) * (0.8 + 0.5 * r0);
    v_WorldPos = pos;
    v_Tip = along;
    v_Sun = ground.w;
    gl_Position = viewProj * vec4(pos, 1.0);
}
