// 頂點著色器傳遞給像素著色器的資料。
struct VSOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

// 記憶體配置必須與 MountainPass::MountainConstants 保持一致。
cbuffer MountainConstants : register(b0)
{
    row_major float4x4 inverseView;
    row_major float4x4 inverseProjection;

    // 近處山體的顏色與整體高度倍率
    float3 mountainColor;
    float mountainHeight;

    // 遠山與水面霧氣混入的顏色，以及決定山形的亂數種子
    float3 hazeColor;
    float mountainSeed;
};

VSOutput VSMain(uint vertexId : SV_VertexID)
{
    static const float2 positions[3] =
    {
        float2(-1.0f, -1.0f),
        float2(-1.0f, 3.0f),
        float2(3.0f, -1.0f)
    };

    const float2 position = positions[vertexId];

    VSOutput output;
    // 放在遠平面（z = 1），搭配 LessEqual 深度測試只覆蓋沒有不透明物體的像素
    output.position = float4(position, 1.0f, 1.0f);
    output.uv = position * float2(0.5f, -0.5f) + 0.5f;
    return output;
}

float3 GetWorldViewDirection(float2 uv)
{
    float2 ndc = uv * 2.0f - 1.0f;
    ndc.y = -ndc.y;

    float4 viewPosition = mul(float4(ndc, 1.0f, 1.0f), inverseProjection);
    viewPosition /= viewPosition.w;

    const float3 viewDirection = normalize(viewPosition.xyz);
    return normalize(mul(float4(viewDirection, 0.0f), inverseView).xyz);
}

// 產生以三維座標為輸入的偽隨機 Hash 值
float Hash(float3 position)
{
    position = frac(position * 0.3183099f + 0.1f);
    position *= 17.0f;
    return frac(position.x * position.y * position.z * (position.x + position.y + position.z));
}

// 計算三維 Value Noise
float ValueNoise(float3 position)
{
    const float3 cell = floor(position);
    float3 interpolation = frac(position);
    interpolation = interpolation * interpolation * (3.0f - 2.0f * interpolation);

    const float nx00 = lerp(Hash(cell), Hash(cell + float3(1.0f, 0.0f, 0.0f)), interpolation.x);
    const float nx10 = lerp(Hash(cell + float3(0.0f, 1.0f, 0.0f)), Hash(cell + float3(1.0f, 1.0f, 0.0f)), interpolation.x);
    const float nx01 = lerp(Hash(cell + float3(0.0f, 0.0f, 1.0f)), Hash(cell + float3(1.0f, 0.0f, 1.0f)), interpolation.x);
    const float nx11 = lerp(Hash(cell + float3(0.0f, 1.0f, 1.0f)), Hash(cell + float3(1.0f, 1.0f, 1.0f)), interpolation.x);

    return lerp(lerp(nx00, nx10, interpolation.y), lerp(nx01, nx11, interpolation.y), interpolation.z);
}

// 疊加四層 Value Noise 作為稜線高度
float Fbm(float3 position)
{
    float value = 0.0f;
    float amplitude = 0.5f;
    float amplitudeSum = 0.0f;

    for (uint iteration = 0; iteration < 4; ++iteration)
    {
        value += ValueNoise(position) * amplitude;
        amplitudeSum += amplitude;
        position = position * 2.03f + float3(17.1f, 31.7f, 11.9f);
        amplitude *= 0.5f;
    }

    return value / amplitudeSum;
}

float4 PSMain(VSOutput input) : SV_Target
{
    const float3 viewDirection = GetWorldViewDirection(input.uv);

    // 以仰角的絕對值判斷稜線，地平線以下自然形成水面倒影
    const float elevation = abs(viewDirection.z);

    // 使用水平方向的單位向量取樣 Noise，避免方位角在相機後方出現接縫
    const float2 azimuthDirection = viewDirection.xy / max(length(viewDirection.xy), 0.0001f);

    // 遠山是連續的低矮稜線，近山則只在部分方位隆起
    const float farRidge = mountainHeight *
        (0.10f + 0.22f * Fbm(float3(azimuthDirection * 7.0f, mountainSeed + 3.1f)));
    const float nearRidge = mountainHeight *
        max(Fbm(float3(azimuthDirection * 2.2f, mountainSeed + 11.7f)) - 0.45f, 0.0f) * 4.0f;

    // 依螢幕空間的變化量柔化稜線邊緣，避免鋸齒
    const float edgeWidth = fwidth(elevation);
    const float farMask = 1.0f - smoothstep(farRidge - edgeWidth, farRidge + edgeWidth, elevation);
    const float nearMask = 1.0f - smoothstep(nearRidge - edgeWidth, nearRidge + edgeWidth, elevation);

    // 靠近水面的山腳混入霧氣，遠山整體也比近山更接近天空顏色
    const float mist = exp(-elevation * 45.0f) * 0.45f;
    const float3 farColor = lerp(lerp(mountainColor, hazeColor, 0.35f), hazeColor, mist);
    const float3 nearColor = lerp(mountainColor, hazeColor, mist * 0.5f);

    // 近山覆蓋在遠山之上
    const float3 ridgeColor = lerp(farColor, nearColor, nearMask);
    const float ridgeAlpha = 1.0f - (1.0f - farMask) * (1.0f - nearMask);

    // 地平線以下視為水面，壓暗天空的倒影
    const float waterAlpha = smoothstep(0.0f, -0.003f, viewDirection.z) * 0.5f;
    const float3 waterColor = mountainColor * 1.5f;

    const float alpha = ridgeAlpha + (1.0f - ridgeAlpha) * waterAlpha;
    const float3 color =
        (ridgeColor * ridgeAlpha + waterColor * (1.0f - ridgeAlpha) * waterAlpha) / max(alpha, 0.0001f);

    return float4(color, alpha);
}
