#pragma once

#include <cstdint>

#include "math/vector.h"
#include "render_pass/cloudscape_camera.h"

struct CloudSettings
{
    std::uint32_t cloudCount = 128;
    float bottomHeight = 5.0f;
    float topHeight = 16.0f;
    float cellSize = 4.5f;
    float densityScale = 0.18f;
    float speed = 0.7f;
    std::uint32_t rayMarchSteps = 72;
    float extinction = 0.9f;
    Vector3 color{1.0f, 0.98f, 0.94f};
    float coverage = 0.72f;
    float densityMultiplier = 3.5f;
    float baseNoiseScale = 0.12f;
    float detailNoiseScale = 0.55f;
    float detailErosion = 0.22f;
    float bottomFadeDistance = 1.5f;
    float topFadeDistance = 4.0f;
    float lightAbsorption = 0.85f;
    std::uint32_t noiseIterations = 5;
    std::uint32_t lightMarchSteps = 6;
    float lightStepSize = 1.75f;
    Vector3 sunDirection{-0.65f, 0.65f, 0.38f};
    float sunIntensity = 1.25f;
    Vector3 sunColor{1.0f, 0.76f, 0.60f};

    // 以下欄位的預設值等同於原本寫死在著色器與相機中的數值
    // 雲層覆蓋遮罩的過渡寬度，數值越大雲的邊緣越柔和
    float coverageSoftness = 0.1f;
    // 朝光面輪廓強化的強度
    float lightFacingStrength = 1.4f;
    // 雲底與雲頂的環境光顏色
    Vector3 ambientBottomColor{0.32f, 0.29f, 0.43f};
    Vector3 ambientTopColor{0.62f, 0.56f, 0.68f};
    // 雲層色調壓縮使用的曝光倍率
    float exposure = 1.5f;
    // 天空漸層的地平線與天頂顏色，以及高度曲線的指數
    Vector3 skyHorizonColor{0.79f, 0.68f, 0.84f};
    Vector3 skyZenithColor{0.27f, 0.37f, 0.66f};
    float skyGradientExponent = 0.5f;
    // 太陽方位上的地平線光暈，強度為零時不產生光暈
    Vector3 sunGlowColor{1.0f, 0.62f, 0.45f};
    float sunGlowIntensity = 0.0f;
    float sunGlowSharpness = 8.0f;
    float sunGlowHeightFalloff = 10.0f;
    // 以 Noise 產生的山脈剪影，高度為零時不繪製
    float mountainHeight = 0.0f;
    Vector3 mountainColor{0.01f, 0.03f, 0.08f};
    float mountainSeed = 0.0f;
    // 雲、天空與太陽三個階段共用的相機
    Vector3 cameraPosition = CloudscapeCamera::position;
    Vector3 cameraTarget = CloudscapeCamera::target;
};
