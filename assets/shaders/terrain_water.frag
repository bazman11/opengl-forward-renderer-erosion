layout(std140) uniform Camera { mat4 view; mat4 projection; mat4 viewProj; vec3 cameraPos; float _pad0; };
#include "light_block.glsl"
#include "pbr_helpers.glsl"
#include "terrain_sky.glsl"
in vec3 v_WorldPos;
in float v_Depth;
in vec2 v_Flow;
out vec4 FragColor;

uniform float u_Time = 0.0;
uniform float u_UnitsPerMeter = 1.0;
uniform float u_MinDepth = 0.05;     // [m] thinner films are not drawn
uniform float u_Turbidity = 0.5;     // 0 = clear lake, 1 = muddy flood water
uniform float u_FogDensity = 0.0003;
uniform vec3  u_FogColor = vec3(0.58, 0.65, 0.78);

// Slope of a sum of small waves, advected by `offset` (both in metres).
vec2 waveSlope(vec2 p)
{
    const float e = 0.35;
    float h  = skyNoise(p) + 0.5 * skyNoise(p * 2.3 + 7.1);
    float hx = skyNoise(p + vec2(e, 0)) + 0.5 * skyNoise((p + vec2(e, 0)) * 2.3 + 7.1);
    float hy = skyNoise(p + vec2(0, e)) + 0.5 * skyNoise((p + vec2(0, e)) * 2.3 + 7.1);
    return vec2(hx - h, hy - h) / e;
}

void main()
{
    float shore = smoothstep(u_MinDepth * 0.5, u_MinDepth * 2.0, v_Depth);
    if (shore <= 0.003) discard;

    vec3  toCam = cameraPos - v_WorldPos;
    float dist  = length(toCam);
    vec3  V = toCam / dist;
    vec3  L = normalize(-u_Directional.direction);
    vec2  p = v_WorldPos.xz / u_UnitsPerMeter;

    // Wavelength grows with the distance so that the surface never turns into noise.
    float distMeters = dist / u_UnitsPerMeter;
    float lambda = max(distMeters * 0.012, 0.35);
    float lod = exp2(floor(log2(lambda)));
    float speed = length(v_Flow);
    vec2  flow = speed > 1e-3 ? v_Flow / speed * min(speed, 4.0) : vec2(0.0);
    // Two phases of the flow map hide the moment when the advected pattern resets.
    float t = u_Time * 0.35, ph0 = fract(t), ph1 = fract(t + 0.5);
    vec2  drift = vec2(0.35, 0.22) * u_Time;
    vec2  s0 = waveSlope((p - flow * ph0 * 2.8 - drift) / lod);
    vec2  s1 = waveSlope((p - flow * ph1 * 2.8 - drift) / lod + 19.7);
    vec2  slope = mix(s0, s1, abs(1.0 - 2.0 * ph0));
    float amp = (0.05 + 0.10 * clamp(speed / 2.0, 0.0, 1.0)) * smoothstep(0.0, 0.6, v_Depth);
    vec3  N = normalize(vec3(-slope.x * amp, 1.0, -slope.y * amp));

    float NdotV = max(dot(N, V), 0.02);
    float fresnel = 0.02 + 0.98 * pow(1.0 - NdotV, 5.0);

    // Light lost on the way to the bottom: clear water turns blue-green, muddy water brown.
    vec3 deep   = mix(vec3(0.010, 0.060, 0.075), vec3(0.135, 0.095, 0.050), u_Turbidity);
    vec3 shallow = mix(vec3(0.060, 0.190, 0.190), vec3(0.230, 0.170, 0.100), u_Turbidity);
    float absorb = mix(0.35, 2.2, u_Turbidity);
    float path = max(v_Depth, 0.0) / max(NdotV, 0.35);
    vec3 sunlight = u_Directional.color * u_Directional.intensity;
    vec3 body = mix(shallow, deep, 1.0 - exp(-path * 0.5)) * (sunlight * max(L.y, 0.0) / PI + u_AmbientColor * u_AmbientIntensity + 0.18);

    vec3 R = reflect(-V, N);
    R.y = abs(R.y);
    vec3 reflection = SkyColor(R, L, u_Time);
    vec3 H = normalize(V + L);
    float spec = pow(max(dot(N, H), 0.0), 320.0) * 10.0;

    float opacity = 1.0 - exp(-path * absorb);
    vec3 color = mix(body, reflection, fresnel) + sunlight * spec * 0.25;

    // Foam: fast water and the very edge of the shore.
    float foamNoise = skyNoise((p - flow * ph0 * 2.8) / lod * 1.7) * 0.6 + skyNoise((p - flow * ph1 * 2.8) / lod * 4.1) * 0.4;
    float foam = smoothstep(1.2, 3.5, speed) * smoothstep(0.52, 0.80, foamNoise);
    color = mix(color, vec3(0.85, 0.87, 0.86), foam * 0.7);

    float alpha = clamp(max(max(opacity, fresnel), foam * 0.8), 0.0, 1.0) * shore;
    float fog = clamp(1.0 - exp(-dist * u_FogDensity), 0.0, 1.0);
    FragColor = vec4(mix(color, u_FogColor, fog), alpha);
}
