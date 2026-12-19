// The rasterizer interpolates color and uv between the three vertices.
struct Varyings
{
    float4 position : SV_POSITION;
    float3 color    : COLOR0;
    float2 uv       : TEXCOORD0;
};
