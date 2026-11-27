#pragma once

#include <array>
#include <memory>

#include "rhi_pass_resources.h"
#include "scene_renderer.h"

struct CloudSettings;

namespace Skyline
{
/// 讀取 G-buffer 與場景深度，將光照結果寫入 HDR 場景色彩。
class SKYLINE_API DeferredLightingPass
{
  public:
    void init(const PassInitContext& context);
    void addPass(RenderGraph& graph, const RenderFrameResources& frame, GBufferResources buffers,
                 const SceneLighting& lighting);
    /// 保留先前繪製的天空，並在背景像素疊加太陽。
    void addPass(RenderGraph& graph, const RenderFrameResources& frame, GBufferResources buffers,
                 const SceneLighting& lighting, const CloudSettings& sun);

  private:
    void addPass(RenderGraph& graph, const RenderFrameResources& frame, GBufferResources buffers,
                 const SceneLighting& lighting, const CloudSettings* sun);

    struct FrameConstants
    {
        std::shared_ptr<RHI::Buffer> buffer;
        std::shared_ptr<RHI::BufferView> view;
    };

    RHI::Device* m_device = nullptr;
    std::unique_ptr<RHI::BindingLayout> m_layout;
    std::unique_ptr<RHI::Pipeline> m_pipeline;
    std::array<FrameConstants, RhiPassResources::frameCount> m_constants;
};
}
