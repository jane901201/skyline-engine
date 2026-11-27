#pragma once

#include <cstdint>

#include "math/matrix.h"
#include "math/vector.h"
#include "render_graph/render_graph.h"
#include "rhi/pipeline.h"

namespace Skyline
{
/// HDR 場景顏色與深度的格式；所有繪製到場景的 Pass 都以此建立 Pipeline
inline constexpr RHI::Format sceneColorFormat = RHI::Format::Rgba16Float;
inline constexpr RHI::Format sceneDepthFormat = RHI::Format::D32Float;
inline constexpr float sunDiskRadius = 0.055f;

/// 繪製到 HDR 場景顏色與深度時使用的附件配置
inline RHI::AttachmentLayout sceneAttachmentLayout()
{
    RHI::AttachmentLayout layout;
    layout.colorCount = 1;
    layout.colorFormats[0] = sceneColorFormat;
    layout.depthFormat = sceneDepthFormat;
    return layout;
}

/// 世界座標以 Y 軸朝上時，轉換到天空、雲層使用的 Z 軸朝上空間（繞 X 軸旋轉 90 度，保持右手性不變）
inline Matrix environmentFromYUpWorld()
{
    Matrix rotation;
    rotation.MakeRotationX(Math::PI * 0.5f);
    return rotation;
}

/// 單一影格的觀察資料，所有 Pass 共用同一份相機
struct RenderView
{
    Matrix view;
    Matrix projection;
    Vector3 position;
    /// 世界空間到環境空間（Z 軸朝上）的旋轉；世界本身就是 Z 軸朝上時為單位矩陣
    Matrix worldToEnvironment = Matrix::Identity;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

/// 環境類 Shader（天空、太陽、雲、山）在環境空間中使用的相機資料
struct EnvironmentView
{
    Matrix inverseView;
    Matrix inverseProjection;
    Vector3 cameraPosition;
};

/// 把 inverseView 接上世界到環境的旋轉，Shader 重建出的視線方向便直接位於環境空間
inline EnvironmentView makeEnvironmentView(const RenderView& view)
{
    EnvironmentView result;
    Matrix inverseView;
    inverseView.Inverse(view.view);
    // Row-vector 慣例：environmentDirection = viewDirection * inverseView * worldToEnvironment
    result.inverseView = inverseView * view.worldToEnvironment;
    result.inverseProjection.Inverse(view.projection);
    result.cameraPosition = view.position;
    view.worldToEnvironment.Apply(result.cameraPosition);
    return result;
}

/// Renderer 在每個影格傳給各 Pass 的共用資源
struct RenderFrameResources
{
    RenderView view;
    RenderGraphTexture sceneColor;
    RenderGraphTexture sceneDepth;
    RenderGraphTexture backBuffer;
};

/// 延遲光照使用的材質附件，深度仍由場景共用。
struct GBufferResources
{
    RenderGraphTexture baseColorMetallic;
    RenderGraphTexture normalRoughness;
};
} // namespace Skyline
