#pragma once

#include "common.h"
#include "math/matrix.h"
#include "math/vector.h"
#include "render_pass.h"
#include "rhi_pass_resources.h"
#include "render_view.h"

// 在雲層之後繪製以 Noise 產生的山脈剪影與水面倒影
class MountainPass final : public RenderPass
{
  public:
    explicit MountainPass(const CloudSettings& settings);

    void init(const PassInitContext& context) override;
    [[deprecated("Replaced by render-graph registration. Use addPasses(RenderGraph&, const RenderFrameResources&).")]]
    void execute(const PassFrameContext& context) override;
    void addPasses(Skyline::RenderGraph& graph, const Skyline::RenderFrameResources& frame) override;
    void setSettings(const CloudSettings& settings);

  private:
    struct MountainConstants
    {
        Matrix inverseView;
        Matrix inverseProjection;
        Vector3 mountainColor;
        float mountainHeight;
        Vector3 hazeColor;
        float mountainSeed;
    };

    static_assert(sizeof(MountainConstants) == 160, "MountainConstants must match the HLSL constant-buffer layout.");

    [[deprecated("Camera now comes from the shared RenderView. Use updateViewConstants(const EnvironmentView&).")]]
    void updateCameraConstants(std::uint32_t width, std::uint32_t height);
    void updateViewConstants(const Skyline::EnvironmentView& view);

    std::unique_ptr<Skyline::RHI::Pipeline> m_rhiPipeline;
    std::unique_ptr<Skyline::RHI::Shader> m_rhiVertexShader;
    std::unique_ptr<Skyline::RHI::Shader> m_rhiPixelShader;
    Skyline::RhiPassResources m_rhiResources;

    MountainConstants m_constants{};
    Vector3 m_cameraPosition;
    Vector3 m_cameraTarget;
};
