// 定義圓周率常數供光照公式使用
static const float PI = 3.14159265359f;

cbuffer PbrConstants : register(b0)
{
    // 物件從 Local Space 轉換到 World Space 的矩陣
    row_major float4x4 world;

    // 物件從 Local Space 轉換到 Clip Space 的 World View Projection 矩陣
    row_major float4x4 worldViewProjection;

    // 相機在 World Space 中的位置
    float3 cameraPosition;

    // 非 0 時輸出線性 HDR 顏色，交由 ToneMapPass 處理；0 時維持原本在 Shader 內做 Reinhard 與 Gamma
    float outputLinearHdr;

    // 材質的基礎顏色
    float3 baseColor;

    // 材質的金屬度
    float metallic;

    // 太陽光在 World Space 中的方向
    float3 sunDirection;

    // 材質的粗糙度
    float roughness;

    // 太陽光顏色
    float3 sunColor;

    // 太陽光強度
    float sunIntensity;
};

struct VSInput
{
    // 頂點在 Local Space 中的位置
    float3 position : POSITION;

    // 頂點在 Local Space 中的法線
    float3 normal : NORMAL;

    // 頂點的 UV 座標
    float2 uv : TEXCOORD;
};

struct VSOutput
{
    // 頂點在 Clip Space 中的位置
    float4 position : SV_POSITION;

    // 頂點在 World Space 中的位置
    float3 worldPosition : POSITION0;

    // 頂點在 World Space 中的法線
    float3 worldNormal : NORMAL;
};

// Vertex Shader 主函式
VSOutput VSMain(VSInput input)
{
    // 建立 Vertex Shader 的輸出資料
    VSOutput output;

    // 將頂點位置從 Local Space 轉換到 World Space
    const float4 worldPosition = mul(float4(input.position, 1.0f), world);

    // 將頂點位置轉換到 Clip Space
    output.position = mul(float4(input.position, 1.0f), worldViewProjection);

    // 儲存 World Space 頂點位置供 Pixel Shader 計算光照
    output.worldPosition = worldPosition.xyz;

    // 將法線轉換到 World Space 並正規化
    output.worldNormal = normalize(mul(input.normal, (float3x3) world));

    // 回傳轉換完成的頂點資料
    return output;
}

// 蒙皮矩陣調色盤的一個元素（與 C++ 的 Matrix 一致：row-vector，直接上傳不轉置）
struct SkinMatrix
{
    row_major float4x4 value;
};

// 蒙皮矩陣調色盤，只有 VSSkinnedMain 使用（VSMain 不會用到，所以靜態網格的 Pipeline 不需要綁定 t0）
StructuredBuffer<SkinMatrix> skinMatrices : register(t0);

struct VSSkinnedInput
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD;

    // 調色盤索引；以 float 存放（RHI 只有浮點頂點格式），2^24 以內的整數可精確表示
    float4 bones : BLENDINDICES;

    // 4 根骨頭的權重，總和為 1
    float4 weights : BLENDWEIGHT;
};

// 蒙皮網格的 Vertex Shader：先以 4 根骨頭的加權矩陣把頂點從綁定姿勢移到目前姿勢，其餘與 VSMain 相同
VSOutput VSSkinnedMain(VSSkinnedInput input)
{
    const uint4 bones = (uint4) (input.bones + 0.5f);

    // 線性混合蒙皮（Linear Blend Skinning）：權重加總的矩陣
    const row_major float4x4 skin = skinMatrices[bones.x].value * input.weights.x +
                                    skinMatrices[bones.y].value * input.weights.y +
                                    skinMatrices[bones.z].value * input.weights.z +
                                    skinMatrices[bones.w].value * input.weights.w;

    // 蒙皮後的位置與法線仍在網格節點的 Local Space
    const float4 skinnedPosition = mul(float4(input.position, 1.0f), skin);
    const float3 skinnedNormal = mul(input.normal, (float3x3) skin);

    VSOutput output;
    output.position = mul(skinnedPosition, worldViewProjection);
    output.worldPosition = mul(skinnedPosition, world).xyz;
    output.worldNormal = normalize(mul(skinnedNormal, (float3x3) world));
    return output;
}

// 計算 GGX Normal Distribution Function
float DistributionGGX(float3 normal, float3 halfVector, float alpha)
{
    // 計算 alpha 的平方
    const float alphaSquared = alpha * alpha;

    // 計算法線與 Half Vector 的內積並限制在 0 到 1
    const float normalDotHalf = saturate(dot(normal, halfVector));

    // 計算 GGX Distribution 的分母中間項
    const float denominator = normalDotHalf * normalDotHalf * (alphaSquared - 1.0f) + 1.0f;

    // 回傳 GGX Normal Distribution 並避免分母過小
    return alphaSquared / max(PI * denominator * denominator, 0.0001f);
}

// 使用 Schlick-GGX 近似計算單一方向的 Geometry Term
float GeometrySchlickGGX(float normalDotDirection, float roughnessValue)
{
    // 根據粗糙度計算 Schlick-GGX 使用的 k 參數
    const float k = ((roughnessValue + 1.0f) * (roughnessValue + 1.0f)) / 8.0f;

    // 回傳 Geometry Term 並避免分母過小
    return normalDotDirection / max(normalDotDirection * (1.0f - k) + k, 0.0001f);
}

// 使用 Schlick Approximation 計算 Fresnel 反射率
float3 FresnelSchlick(float cosine, float3 reflectance)
{
    // 根據入射角度從基礎反射率逼近 Fresnel Effect
    return reflectance + (1.0f - reflectance) * pow(1.0f - saturate(cosine), 5.0f);
}



// 前向與延遲路徑共用同一份線性光照公式。
float3 EvaluateLighting(float3 worldPosition, float3 normal, float3 cameraPosition, float3 baseColor,
                        float metallic, float roughness, float3 sunDirection, float3 sunColor, float sunIntensity)
{
    // 計算表面指向相機的 View Direction
    const float3 viewDirection = normalize(cameraPosition - worldPosition);

    // 正規化光源方向
    const float3 lightDirection = normalize(sunDirection);

    // 計算 View Direction 與 Light Direction 中間的 Half Vector
    const float3 halfVector = normalize(viewDirection + lightDirection);

    // 計算法線與光源方向的內積
    const float normalDotLight = saturate(dot(normal, lightDirection));

    // 計算法線與視線方向的內積
    const float normalDotView = saturate(dot(normal, viewDirection));

    // 根據金屬度在非金屬預設反射率與 Base Color 之間插值
    const float3 f0 = lerp(0.04f.xxx, baseColor, metallic);

    // 將 Roughness 平方轉換為 GGX 使用的 alpha 並設定最小值
    const float alpha = max(roughness * roughness, 0.0025f);

    // 計算 GGX Normal Distribution
    const float distribution = DistributionGGX(normal, halfVector, alpha);

    // 分別計算 View 與 Light 方向的 Geometry Term 後相乘
    const float geometry = GeometrySchlickGGX(normalDotView, roughness) *
                           GeometrySchlickGGX(normalDotLight, roughness);

    // 計算目前角度下的 Fresnel 反射率
    const float3 fresnel = FresnelSchlick(dot(halfVector, viewDirection), f0);

    // 使用 Cook-Torrance BRDF 計算 Specular Reflection
    const float3 specular = distribution * geometry * fresnel /
                            max(4.0f * normalDotView * normalDotLight, 0.0001f);

    // 計算 Diffuse Reflection 所占比例並排除金屬材質的 Diffuse 成分
    const float3 diffuseWeight = (1.0f - fresnel) * (1.0f - metallic);

    // 根據光源顏色與強度計算入射 Radiance
    const float3 radiance = sunColor * sunIntensity;

    // 結合 Lambert Diffuse 與 Cook-Torrance Specular 計算直接光照
    const float3 directLighting = (diffuseWeight * baseColor / PI + specular) * radiance * normalDotLight;

    // 加入簡單的環境光並降低金屬材質的環境 Diffuse
    const float3 ambient = baseColor * (0.025f * (1.0f - metallic));

    // 合併直接光照與環境光得到 HDR 顏色
    return directLighting + ambient;
}

float4 PSMain(VSOutput input) : SV_TARGET
{
    const float3 mappedColor = EvaluateLighting(input.worldPosition, normalize(input.worldNormal), cameraPosition,
        baseColor, metallic, roughness, sunDirection, sunColor, sunIntensity);
    // 透過 Render Graph 繪製時，色調映射與 Gamma 校正集中在 ToneMapPass
    if (outputLinearHdr != 0.0f)
        return float4(mappedColor, 1.0f);

    // 使用 Reinhard Tone Mapping 將 HDR 顏色映射到較低動態範圍
    const float3 toneMapped = mappedColor / (mappedColor + 1.0f);

    // 執行 Gamma Correction 後輸出不透明顏色
    return float4(pow(toneMapped, 1.0f / 2.2f), 1.0f);
}

struct GBufferOutput
{
    float4 baseColorMetallic : SV_Target0;
    float4 normalRoughness : SV_Target1;
};

GBufferOutput PSGBuffer(VSOutput input)
{
    GBufferOutput result;
    result.baseColorMetallic = float4(baseColor, metallic);
    // 將世界法線從 [-1, 1] 映射至 UNORM 的 [0, 1]。
    result.normalRoughness = float4(normalize(input.worldNormal) * 0.5f + 0.5f, roughness);
    return result;
}

#include "sun_disk.hlsli"

cbuffer DeferredConstants : register(b1)
{
    row_major float4x4 inverseViewProjection;
    float3 deferredCameraPosition;
    float deferredLightIntensity;
    float3 deferredLightDirection;
    float inverseWidth;
    float3 deferredLightColor;
    float inverseHeight;
    float3 deferredSunDirection;
    float deferredSunRadius;
    float3 deferredSunColor;
    float deferredSunIntensity;
    float3 deferredEnvironmentUp;
    uint deferredSunEnabled;
};

Texture2D<float4> baseColorMetallicTexture : register(t1);
Texture2D<float4> normalRoughnessTexture : register(t2);
Texture2D<float> deferredDepth : register(t3);

float4 VSDeferred(uint id : SV_VertexID) : SV_POSITION
{
    const float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

float4 PSDeferred(float4 position : SV_POSITION) : SV_TARGET
{
    const int3 pixel = int3(int2(position.xy), 0);
    const float depth = deferredDepth.Load(pixel);
    const float2 ndc = position.xy * float2(2.0f * inverseWidth, -2.0f * inverseHeight) + float2(-1, 1);
    if (depth >= 1.0f)
    {
        if (deferredSunEnabled == 0)
            discard;

        const float4 farWorld = mul(float4(ndc, 1.0f, 1.0f), inverseViewProjection);
        const float3 ray = normalize(farWorld.xyz / farWorld.w - deferredCameraPosition);
        const float3 sunDirection = normalize(deferredSunDirection);
        const float4 sun = EvaluateSunDisk(dot(ray, sunDirection), dot(sunDirection, deferredEnvironmentUp),
            deferredSunRadius, deferredSunColor, deferredSunIntensity);
        return float4(sun.rgb * sun.a, sun.a);
    }

    const float4 baseMetal = baseColorMetallicTexture.Load(pixel);
    const float4 normalRough = normalRoughnessTexture.Load(pixel);
    const float3 normal = normalize(normalRough.xyz * 2.0f - 1.0f);
    const float4 world = mul(float4(ndc, depth, 1), inverseViewProjection);
    return float4(EvaluateLighting(world.xyz / world.w, normal, deferredCameraPosition, baseMetal.rgb,
        baseMetal.a, normalRough.a, deferredLightDirection, deferredLightColor, deferredLightIntensity), 1);
}
