// Analytic daylight sky used for the background and for water reflections (linear HDR).
float skyHash(vec2 p) { return fract(sin(dot(p, vec2(41.31, 289.17))) * 43758.5453); }
float skyNoise(vec2 p)
{
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(skyHash(i), skyHash(i + vec2(1, 0)), f.x), mix(skyHash(i + vec2(0, 1)), skyHash(i + vec2(1, 1)), f.x), f.y);
}

vec3 SkyColor(vec3 dir, vec3 sunDir, float time)
{
    float up = max(dir.y, 0.0);
    vec3 sky = mix(vec3(0.50, 0.62, 0.78), vec3(0.10, 0.24, 0.55), pow(up, 0.55));
    sky = mix(sky, vec3(0.62, 0.68, 0.76), exp(-up * 14.0) * 0.7);
    float sun = max(dot(dir, sunDir), 0.0);
    sky += vec3(1.0, 0.85, 0.6) * (0.18 * pow(sun, 12.0) + 0.5 * pow(sun, 250.0));
    if (up > 0.02)
    {
        vec2 p = dir.xz / (up + 0.12) * 1.6 + time * 0.004;
        float c = 0.5 * skyNoise(p) + 0.25 * skyNoise(p * 2.1) + 0.125 * skyNoise(p * 4.3) + 0.0625 * skyNoise(p * 8.7);
        float cloud = smoothstep(0.50, 0.78, c) * smoothstep(0.02, 0.22, up);
        sky = mix(sky, vec3(0.95, 0.96, 0.98) * (0.75 + 0.35 * pow(sun, 3.0)), cloud * 0.75);
    }
    return sky;
}
