layout(std140) uniform Camera { mat4 view; mat4 projection; mat4 viewProj; vec3 cameraPos; float _pad0; };
#include "light_block.glsl"
#include "terrain_sky.glsl"
in vec2 v_Ndc;
out vec4 FragColor;
uniform float u_Time = 0.0;
void main()
{
    vec3 v = vec3(v_Ndc.x / projection[0][0], v_Ndc.y / projection[1][1], -1.0);
    vec3 dir = normalize(transpose(mat3(view)) * v);
    FragColor = vec4(SkyColor(dir, normalize(-u_Directional.direction), u_Time), 1.0);
}
