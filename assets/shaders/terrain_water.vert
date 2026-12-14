layout(std140) uniform Camera { mat4 view; mat4 projection; mat4 viewProj; vec3 cameraPos; float _pad0; };
layout(location = 0) in vec3 a_Position;
layout(location = 1) in float a_Depth; // [m], negative where the surface continues into the bank
layout(location = 2) in vec2 a_Flow;   // [m/s]
out vec3 v_WorldPos;
out float v_Depth;
out vec2 v_Flow;
void main()
{
    v_WorldPos = a_Position;
    v_Depth = a_Depth;
    v_Flow = a_Flow;
    gl_Position = viewProj * vec4(a_Position, 1.0);
}
