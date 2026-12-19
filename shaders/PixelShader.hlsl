#include "Varyings.hlsli"

Texture2D<float> checker : register(t0);
SamplerState linearClamp : register(s0);

cbuffer Display : register(b1)
{
    uint mode;
};

float4 main(Varyings input) : SV_TARGET
{
    // See DisplayMode in Renderer.h. All modes use the same vertex shader.
    if (mode == 1) // Vertex color
        return float4(input.color, 1.0);

    if (mode == 2) // Visualize U as red and V as green
        return float4(input.uv, 0.0, 1.0);

    float brightness = checker.Sample(linearClamp, input.uv);
    return float4(input.color * brightness, 1.0);
}
