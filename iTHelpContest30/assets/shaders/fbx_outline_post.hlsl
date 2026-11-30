Texture2D<float4> sceneColor : register(t0);
Texture2D<float4> source : register(t1);
Texture2D<float4> sharpOutline : register(t2);
SamplerState linearClamp : register(s0);
cbuffer PostConstants : register(b0)
{
    float2 viewportSize;
    float thickness;
    float glowStrength;
    float4 outlineColor;
    uint mode;
    float glowSpacing;
    float2 padding;
};
float4 VSMain(uint id : SV_VertexID) : SV_POSITION
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}
float sampleSource(float2 uv) { return source.SampleLevel(linearClamp, uv, 0).r; }
float4 PSMain(float4 position : SV_POSITION) : SV_TARGET
{
    float2 uv = position.xy / viewportSize;
    if (mode == 0)
    {
        // 八方向膨脹後扣除中心遮罩，僅保留外輪廓。
        const float2 directions[8] = {
            float2(1, 0), float2(-1, 0), float2(0, 1), float2(0, -1),
            float2(0.707107f, 0.707107f), float2(-0.707107f, 0.707107f),
            float2(0.707107f, -0.707107f), float2(-0.707107f, -0.707107f)};
        float center = sampleSource(uv);
        float expanded = center;
        // 逐像素掃描半徑，避免細小物件在較大厚度時產生斷裂。
        for (int radius = 1; radius <= (int)thickness; ++radius)
            [unroll] for (int i = 0; i < 8; ++i)
                expanded = max(expanded, sampleSource(uv + directions[i] * radius / viewportSize));
        return saturate(expanded - center);
    }
    // 水平與垂直各使用九次高斯取樣；垂直階段同時合成畫面。
    const float weights[5] = {0.227027f, 0.1945946f, 0.1216216f, 0.054054f, 0.016216f};
    float2 stepUV = (mode == 1 ? float2(glowSpacing, 0) : float2(0, glowSpacing)) / viewportSize;
    float blurred = sampleSource(uv) * weights[0];
    [unroll] for (int j = 1; j <= 4; ++j)
        blurred += (sampleSource(uv + j * stepUV) + sampleSource(uv - j * stepUV)) * weights[j];
    if (mode == 1) return blurred;
    float4 color = sceneColor.SampleLevel(linearClamp, uv, 0);
    // 場景先以透明黑清除，在合成時補上背景色。
    float3 background = float3(0.015f, 0.02f, 0.035f);
    float3 scene = color.rgb + background * (1.0f - color.a);
    float edge = sharpOutline.SampleLevel(linearClamp, uv, 0).r;
    return float4(scene + outlineColor.rgb * (edge + glowStrength * blurred), 1.0f);
}
