cbuffer ReceiverConstants : register(b0)
{
    row_major float4x4 worldViewProjection;
    row_major float4x4 world;
};

struct VSOutput
{
    float4 position : SV_POSITION;
    float2 ground : TEXCOORD0;
};

VSOutput VSMain(float3 position : POSITION)
{
    VSOutput output;
    output.position = mul(float4(position, 1), worldViewProjection);
    output.ground = mul(float4(position, 1), world).xz;
    return output;
}

float4 PSMain(VSOutput input) : SV_TARGET
{
    // 地面格線提供固定的世界座標參考。
    const float2 distanceToLine = abs(frac(input.ground + 0.5f) - 0.5f);
    const float2 pixelWidth = max(fwidth(input.ground), 0.0001f);
    const float2 lineCoverage = 1.0f - saturate(distanceToLine / pixelWidth);
    const float grid = max(lineCoverage.x, lineCoverage.y);
    return float4(lerp(float3(0.11f, 0.14f, 0.18f), float3(0.21f, 0.25f, 0.30f), grid), 1);
}
