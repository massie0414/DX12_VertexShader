#include "Varyings.hlsli"

cbuffer Transform : register(b0)
{
    row_major float4x4 worldViewProjection;
};

struct VertexInput
{
    float3 position : POSITION;
    float3 color    : COLOR0;
    float2 uv       : TEXCOORD0;
};

Varyings main(VertexInput input)
{
    Varyings output;
    // Object space -> clip space. The rasterizer performs the divide by w.
    output.position = mul(float4(input.position, 1.0), worldViewProjection);
    output.color = input.color;
    output.uv = input.uv;
    return output;
}
