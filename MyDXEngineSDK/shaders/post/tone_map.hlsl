// 記憶體配置必須與 ToneMapPass::ToneMapConstants 保持一致
cbuffer ToneMapConstants : register(b0)
{
    // 0 = None、1 = Exponential、2 = Reinhard，對應 C++ 的 ToneMapOperator
    uint toneOperator;
    float exposure;
    uint applyGamma;
    float inverseGamma;
};

// Render Graph 提供的 HDR 場景顏色
Texture2D<float4> sceneColor : register(t0);

float4 VSMain(uint vertexId : SV_VertexID) : SV_Position
{
    static const float2 positions[3] =
    {
        float2(-1.0f, -1.0f),
        float2(-1.0f, 3.0f),
        float2(3.0f, -1.0f)
    };
    return float4(positions[vertexId], 0.0f, 1.0f);
}

float4 PSMain(float4 position : SV_Position) : SV_Target
{
    // 場景顏色與 Back Buffer 尺寸相同，因此直接以像素座標讀取，不需要取樣器
    float3 color = sceneColor.Load(int3(position.xy, 0)).rgb;

    if (toneOperator == 1)
    {
        color = 1.0f - exp(-color * exposure);
    }
    else if (toneOperator == 2)
    {
        color *= exposure;
        color = color / (color + 1.0f);
    }

    if (applyGamma != 0)
        color = pow(saturate(color), inverseGamma);

    return float4(color, 1.0f);
}
