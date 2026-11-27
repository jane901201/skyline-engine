#pragma once

#include <array>
#include <memory>
#include <optional>
#include <vector>

#include "math/matrix.h"
#include "render_pass.h"
#include "rhi_pass_resources.h"
#include "skyline_api.h"

namespace Skyline
{
class Scene;

/// 在不透明階段之後，從場景深度重建可見表面並投影線性 RGBA 貼圖。
class SKYLINE_API DecalPass final : public RenderPass
{
  public:
    DecalPass() = default;
    [[deprecated("Single-projector rendering was replaced by scene decals. Use DecalPass() and addSceneDecals().")]]
    explicit DecalPass(std::shared_ptr<RHI::Texture> decal);

    /// 附件配置使用場景色彩格式，深度貼圖由 Render Graph 提供。
    void init(const PassInitContext& context) override;
    [[deprecated("Projector transforms now come from scene decal nodes. Use Decal::SetLocalTransform().")]]
    void setProjector(const Matrix& worldToClip) noexcept;
    [[deprecated("Single-projector registration was replaced by addSceneDecals().")]]
    void addPasses(RenderGraph& graph, const RenderFrameResources& frame) override;
    void addSceneDecals(RenderGraph& graph, const RenderFrameResources& frame, const Scene& scene,
                        std::optional<RHI::Viewport> viewport = std::nullopt);

  private:
    struct Draw
    {
        std::shared_ptr<RHI::Texture> texture;
        Matrix worldToClip;
    };

    struct FrameBindings
    {
        std::shared_ptr<RHI::Buffer> constants;
        std::vector<std::shared_ptr<RHI::BufferView>> constantViews;
    };

    void addDraws(RenderGraph& graph, const RenderFrameResources& frame, std::vector<Draw> draws,
                  std::optional<RHI::Viewport> viewport);

    std::shared_ptr<RHI::Texture> m_decal;
    RHI::Device* m_device = nullptr;
    std::unique_ptr<RHI::BindingLayout> m_layout;
    std::unique_ptr<RHI::Pipeline> m_pipeline;
    std::array<FrameBindings, RhiPassResources::frameCount> m_frames;
    Matrix m_worldToClip = Matrix::Identity;
};
}
