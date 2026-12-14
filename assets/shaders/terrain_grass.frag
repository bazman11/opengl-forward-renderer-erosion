layout(std140) uniform Camera { mat4 view; mat4 projection; mat4 viewProj; vec3 cameraPos; float _pad0; };
#include "light_block.glsl"
in vec3 v_Color;
in vec3 v_Normal;
in vec3 v_WorldPos;
in float v_Tip;
in float v_Sun;
out vec4 FragColor;
uniform float u_FogDensity = 0.0003;
uniform vec3  u_FogColor = vec3(0.58, 0.65, 0.78);
void main()
{
    vec3 L = normalize(-u_Directional.direction);
    vec3 V = normalize(cameraPos - v_WorldPos);
    vec3 N = normalize(v_Normal);
    float diffuse = max(dot(N, L), 0.0);
    float through = pow(max(dot(-V, L), 0.0), 3.0) * 0.5; // light shining through the blade
    vec3 sun = u_Directional.color * u_Directional.intensity / 3.14159265 * mix(0.25, 1.0, v_Sun);
    float occlusion = mix(0.35, 1.0, v_Tip);              // darker between the blades
    vec3 color = v_Color * occlusion * (sun * (diffuse + through * vec3(0.9, 1.0, 0.4)) + u_AmbientColor * u_AmbientIntensity + 0.18);
    float fog = clamp(1.0 - exp(-length(cameraPos - v_WorldPos) * u_FogDensity), 0.0, 1.0);
    FragColor = vec4(mix(color, u_FogColor, fog), 1.0);
}
