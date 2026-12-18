#version 330 core
#include "include/backend.glsl"

layout (location = 0) in vec2 aQuad;
layout (location = 1) in vec4 aPosScale; // xyz = base no terreno, w = final_scale
layout (location = 2) in vec4 aDimLayer; // x = half_w, y = y_min, z = y_max, w = signed (layer + 1)

#include "include/camera_block.glsl"

IO_LOCATION(0) out vec2  v_uv;
IO_LOCATION(1) out float v_layer;
IO_LOCATION(2) out vec3  v_world_pos;
IO_LOCATION(3) out float v_height_norm;
IO_LOCATION(4) out vec3  v_normal;

void main()
{
    vec3 cam_right = vec3(view[0][0], 0.0, view[2][0]);
    float rlen = length(cam_right);
    cam_right = (rlen > 1e-5) ? (cam_right / rlen) : vec3(1.0, 0.0, 0.0);

    vec3 cam_fwd = vec3(-view[0][2], 0.0, -view[2][2]);
    float flen = length(cam_fwd);
    cam_fwd = (flen > 1e-5) ? (cam_fwd / flen) : vec3(0.0, 0.0, -1.0);

    float s      = aPosScale.w;
    float half_w = aDimLayer.x * s;
    float y_off  = mix(aDimLayer.y * s, aDimLayer.z * s, aQuad.y);
    vec3  wpos   = aPosScale.xyz + cam_right * (aQuad.x * half_w) + vec3(0.0, y_off, 0.0);

    gl_Position        = projection * view * vec4(wpos, 1.0);
    gl_ClipDistance[0] = dot(vec4(wpos, 1.0), clip_plane);

    float u       = aQuad.x * 0.5 + 0.5;
    v_uv          = vec2((aDimLayer.w < 0.0) ? (1.0 - u) : u, aQuad.y);
    v_layer       = abs(aDimLayer.w) - 1.0;
    v_world_pos   = wpos;
    v_height_norm = aQuad.y;
    v_normal      = normalize(cam_right * (aQuad.x * 0.55) + vec3(0.0, 0.55 + aQuad.y * 0.45, 0.0) - cam_fwd * 0.45);
}
