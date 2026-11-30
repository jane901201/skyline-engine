// Render Graph 測試用：讀取前一個 Pass 的顏色與深度，輸出 (顏色.rgb, 深度)
Texture2D<float4> sourceColor : register(t0);
Texture2D<float> sourceDepth : register(t1);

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
    const int3 pixel = int3(position.xy, 0);
    return float4(sourceColor.Load(pixel).rgb, sourceDepth.Load(pixel));
}
