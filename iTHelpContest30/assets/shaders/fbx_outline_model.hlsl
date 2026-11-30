cbuffer TransformConstants : register(b0)
{
    row_major float4x4 worldViewProjection;
    row_major float4x4 world;
};
struct VSInput { float3 position : POSITION; float3 normal : NORMAL; };
struct VSOutput { float4 position : SV_POSITION; float3 normal : NORMAL; };
VSOutput VSMain(VSInput input)
{
    VSOutput output;
    output.position = mul(float4(input.position, 1), worldViewProjection);
    // 世界矩陣僅包含旋轉，因此可直接轉換法線。
    output.normal = mul(float4(input.normal, 0), world).xyz;
    return output;
}
float4 PSMain(VSOutput input) : SV_TARGET
{
    float light = 0.25f + 0.75f * saturate(dot(normalize(input.normal), normalize(float3(-1, 2, -3))));
    return float4(float3(0.35f, 0.42f, 0.5f) * light, 1);
}
float4 PSMask(VSOutput input) : SV_TARGET { return 1.0f; }
