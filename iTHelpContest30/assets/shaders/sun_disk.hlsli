#ifndef SKYLINE_SUN_DISK_HLSLI
#define SKYLINE_SUN_DISK_HLSLI

float4 EvaluateSunDisk(float alignment, float elevation, float radius, float3 color, float intensity)
{
    const float discEdge = cos(radius);
    const float sunDisc = smoothstep(cos(radius * 1.12f), discEdge, alignment);
    const float glow = smoothstep(cos(radius * 4.0f), discEdge, alignment);
    const float aboveHorizon = smoothstep(-radius, radius, elevation);
    const float alpha = saturate(sunDisc + glow * 0.16f) * aboveHorizon;
    return float4(color * intensity * (sunDisc + glow * 0.2f), alpha);
}

#endif
