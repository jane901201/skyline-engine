// 全螢幕三角形的頂點著色器輸出資料
struct FullscreenVertexOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

// 記憶體配置必須與 CommonPass::CameraConstants 保持一致
cbuffer CameraConstants : register(b0)
{
    row_major float4x4 inverseView;
    row_major float4x4 inverseProjection;
    float3 cameraPosition;
    float cameraPadding;

    // 天空漸層的地平線顏色與高度曲線指數
    float3 skyHorizonColor;
    float skyGradientExponent;

    // 天空漸層的天頂顏色與地平線光暈強度
    float3 skyZenithColor;
    float sunGlowIntensity;

    // 地平線光暈的顏色與方位集中程度
    float3 sunGlowColor;
    float sunGlowSharpness;

    // 太陽方向與光暈隨仰角衰減的速度
    float3 sunDirection;
    float sunGlowHeightFalloff;
};

// 根據頂點編號建立覆蓋整個畫面的三角形
FullscreenVertexOutput VSMain(uint vertexId : SV_VertexID)
{
    static const float2 positions[3] =
    {
        float2(-1.0f, -1.0f),
        float2(-1.0f, 3.0f),
        float2(3.0f, -1.0f)
    };

    const float2 position = positions[vertexId];

    FullscreenVertexOutput output;
    // 放在遠平面（z = 1），搭配 LessEqual 深度測試只覆蓋沒有不透明物體的像素
    output.position = float4(position, 1.0f, 1.0f);
    output.uv = position * float2(0.5f, -0.5f) + 0.5f;
    return output;
}

// 將螢幕 UV 轉換成世界空間的觀察方向
float3 getWorldViewDirection(float2 uv)
{
    float2 ndc = uv * 2.0f - 1.0f;
    ndc.y = -ndc.y;

    float4 viewPosition = mul(float4(ndc, 1.0f, 1.0f), inverseProjection);
    viewPosition /= viewPosition.w;

    const float3 viewDirection = normalize(viewPosition.xyz);
    return normalize(mul(float4(viewDirection, 0.0f), inverseView).xyz);
}

// 產生 CommonPass 使用的天空漸層背景
float4 PSMain(FullscreenVertexOutput input) : SV_Target
{
    const float3 viewDirection = getWorldViewDirection(input.uv);

    // 此引擎的世界座標使用 Z 軸作為上方向
    const float height = pow(saturate(viewDirection.z), skyGradientExponent);
    float3 color = lerp(skyHorizonColor, skyZenithColor, height);

    // 計算視線與太陽在水平面上的方位接近程度
    const float2 sunAzimuth = sunDirection.xy / max(length(sunDirection.xy), 0.0001f);
    const float azimuthAlignment =
        saturate(dot(viewDirection.xy, sunAzimuth) / max(length(viewDirection.xy), 0.0001f));

    // 光暈只出現在太陽方位附近的地平線，並隨仰角快速衰減
    const float elevation = abs(viewDirection.z);
    const float glowCore = pow(azimuthAlignment, sunGlowSharpness) * exp(-elevation * sunGlowHeightFalloff);

    // 較寬較高的外暈讓光暈向周圍天空漸層過渡
    const float glowHalo = pow(azimuthAlignment, sunGlowSharpness * 0.25f) *
        exp(-elevation * sunGlowHeightFalloff * 0.35f) * 0.3f;

    // 以指數曲線取代截斷，核心保留光暈顏色，外圍與天空混成粉紫色
    const float glow = 1.0f - exp(-(glowCore + glowHalo) * sunGlowIntensity);
    color = lerp(color, sunGlowColor, glow);

    return float4(color, 1.0f);
}
