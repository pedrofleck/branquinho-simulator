#version 330 core

layout (location = 0) in vec3 aPos;

uniform mat4 u_view_rot;
uniform mat4 u_projection;

out vec3 v_dir;

void main()
{
    v_dir = aPos;
    vec4 pos = u_projection * u_view_rot * vec4(aPos, 1.0);
    gl_Position = pos.xyww;
}
