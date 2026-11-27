Texture2D<float> sceneDepth : register(t0);
Texture2D<float4> decalTexture : register(t1);
SamplerState decalSampler : register(s0);

cbuffer DecalConstants : register(b0)
{
    row_major float4x4 inverseViewProjection;
    row_major float4x4 worldToDecalClip;
    float2 inverseViewport;
    float2 viewportOrigin;
};

float4 VSMain(uint id : SV_VertexID) : SV_POSITION
{
    const float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

float4 PSMain(float4 position : SV_POSITION) : SV_TARGET
{
    const float depth = sceneDepth.Load(int3(int2(position.xy), 0));
    // 深度清除值代表背景，沒有可接收投影的表面。
    if (depth >= 1.0f)
        discard;

    const float2 ndc = (position.xy - viewportOrigin) * inverseViewport * float2(2, -2) + float2(-1, 1);
    const float4 world = mul(float4(ndc, depth, 1), inverseViewProjection);
    const float4 projector = mul(float4(world.xyz / world.w, 1), worldToDecalClip);
    if (projector.w <= 0 || any(abs(projector.xy) > projector.w) ||
        projector.z < 0 || projector.z > projector.w)
        discard;

    const float2 uv = projector.xy / projector.w * float2(0.5f, -0.5f) + 0.5f;
    return decalTexture.SampleLevel(decalSampler, uv, 0);
}
