#pragma once

#include "constant_buffer.h"
#include "common.h"
#include "math/matrix.h"
#include "pipeline_state.h"
#include "render_pass.h"
#include "shader.h"
#include "math/vector.h"
#include "rhi_pass_resources.h"
#include "render_view.h"

class SKYLINE_API CommonPass final : public RenderPass
{
  public:
    explicit CommonPass(const CloudSettings& settings);

    void setSettings(const CloudSettings& settings);

    [[deprecated("Replaced by RHI ownership. Use init(PassInitContext).")]]
    void init(const RenderPassInitContext& context) override;
    [[deprecated("Replaced by neutral PassInitContext. Use init(PassInitContext).")]]
    void init(const RhiRenderPassInitContext& context) override;
    void init(const PassInitContext& context) override;
    [[deprecated("Replaced by neutral commands. Use execute(PassFrameContext).")]]
    void execute(const RenderFrameContext& context) override;
    [[deprecated("Replaced by render-graph registration. Use addPasses(RenderGraph&, const RenderFrameResources&).")]]
    void execute(const PassFrameContext& context) override;
    void addPasses(Skyline::RenderGraph& graph, const Skyline::RenderFrameResources& frame) override;

  private:
    struct CameraConstants
    {
        Matrix inverseView;
        Matrix inverseProjection;
        Vector3 cameraPosition;
        float padding;
        Vector3 skyHorizonColor;
        float skyGradientExponent;
        Vector3 skyZenithColor;
        float sunGlowIntensity;
        Vector3 sunGlowColor;
        float sunGlowSharpness;
        Vector3 sunDirection;
        float sunGlowHeightFalloff;
    };

    static_assert(sizeof(CameraConstants) == 208,
                  "CameraConstants must match the HLSL constant-buffer layout.");

    [[deprecated("Camera now comes from the shared RenderView. Use updateViewConstants(const EnvironmentView&).")]]
    void updateCameraConstants(UINT width, UINT height);
    void updateViewConstants(const Skyline::EnvironmentView& view);
    [[deprecated("Legacy resource path retained after RHI migration. Use execute() with RHI initialization.")]]
    void executeLegacy(const RenderFrameContext& context);
    bool m_useRhiResources = false;
    std::unique_ptr<Skyline::RHI::Pipeline> m_rhiPipeline;
    Skyline::RhiPassResources m_rhiResources;

    Shader m_vertexShader;
    std::unique_ptr<Skyline::RHI::Shader> m_rhiVertexShader;
    std::unique_ptr<Skyline::RHI::Shader> m_rhiPixelShader;
    Shader m_pixelShader;
    PipelineState m_pipelineState;
    ConstantBuffer m_cameraConstantBuffer;
    CameraConstants m_cameraConstants{};
    Vector3 m_cameraPosition;
    Vector3 m_cameraTarget;
};
