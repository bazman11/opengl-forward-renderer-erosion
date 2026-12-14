out vec2 v_Ndc;
void main()
{
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)) * 2.0 - 1.0;
    v_Ndc = p;
    gl_Position = vec4(p, 1.0, 1.0); // on the far plane: only background pixels pass GL_LEQUAL
}
