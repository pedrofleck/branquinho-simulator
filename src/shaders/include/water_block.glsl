// ============================================================================
// water_block.glsl - Estado da superfície da água (tempo, aparência, ondas)
//
// Incluído pelos shaders de vértice e de fragmento da água. Preenchido a cada
// Water::Draw() (water.cpp) e espelhado em C++ por gfx::WaterBlock
// (include/gfx/uniform_blocks.h): ao mudar algo aqui, mude lá também.
// ============================================================================

#define MAX_WATER_RIPPLES 32 // igual a Water::kMaxRipples
#define MAX_WATER_WAKES   64 // igual a Water::kMaxWakePoints

layout(std140, set = 0, binding = 3) uniform WaterBlock
{
    // Estado de tempo, câmera e projeção
    float u_Time;
    float u_WaterPlaneY;
    float u_NearPlane;
    float u_FarPlane;
    int   u_HasPlanarReflection;
    int   u_HasRefraction;
    int   u_IsPerspective;
    float u_WaveAmplitude;        // Ondulação suave (vertex shader)

    // Cor e profundidade (Beer-Lambert)
    vec3  u_ShallowColor;
    float u_FakeDepthSlope;
    vec3  u_DeepColor;
    float u_FakeDepthMax;
    vec3  u_Extinction;
    float u_SoftEdgeDepth;
    vec3  u_FoamColor;
    float u_FoamDepth;

    // Normal maps em fluxo, distorções, Fresnel, especular, cáusticas e espuma
    vec2  u_FlowSpeed1;
    vec2  u_FlowSpeed2;
    float u_NormalStrength;
    float u_RefractionDistortion;
    float u_ReflectionDistortion;
    float u_FlowTiling1;
    float u_FlowTiling2;
    float u_FresnelF0;
    float u_FresnelPower;
    float u_FresnelStrength;
    float u_ReflectionDarken;
    float u_SpecularShininess;
    float u_SpecularIntensity;
    float u_CausticIntensity;
    float u_CausticScale;
    float u_CausticSpeed;
    float u_CausticDepthFalloff;
    float u_FoamIntensity;
    float u_FoamScale;
    float u_WaveFrequency;        // Ondulação suave (vertex shader)
    float u_WaveSpeed;

    vec4  u_Ripples[MAX_WATER_RIPPLES];   // (x, z, startTime, strength)
    vec4  u_WakePoints[MAX_WATER_WAKES];  // esteira dos patos: (x, z, startTime, strength)
};
