#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>

#include <DirectXMath.h>

#include "render_pass.h"
#include "rhi_pass_resources.h"
#include "skyline_api.h"

namespace Skyline
{
struct RenderView;

struct ParticleSettings
{
    static constexpr std::uint32_t capacity = 100000;

    std::uint32_t count = 10000;
    float boundarySize = 7.0f;
    float speed = 2.0f;
    float lifetime = 8.0f;
    float size = 0.06f;
    DirectX::XMFLOAT4 color{0.2f, 0.65f, 1.0f, 0.85f};
};

class SKYLINE_API ParticlePass final : public RenderPass
{
  public:
    explicit ParticlePass(const ParticleSettings& settings = {});

    void init(const PassInitContext& context) override;
    void setSettings(const ParticleSettings& settings);
    void reset() noexcept;
    [[nodiscard]] std::uint32_t dispatchGroupCount() const noexcept;

    void addPasses(RenderGraph& graph, const RenderFrameResources& frame) override;
    /// 手動記錄時，每影格先呼叫 simulate，再於綁定色彩及深度附件後呼叫 draw。
    void simulate(RHI::CommandContext& commands, std::uint32_t frameIndex, float deltaTime);
    void draw(RHI::CommandContext& commands, std::uint32_t frameIndex, const RenderView& view);

  private:
    struct FrameResources
    {
        std::shared_ptr<RHI::Buffer> simulationConstants;
        std::shared_ptr<RHI::Buffer> drawConstants;
        std::unique_ptr<RHI::BindingSet> simulationBindings;
        std::unique_ptr<RHI::BindingSet> drawBindings;
    };

    ParticleSettings m_settings;
    std::unique_ptr<RHI::Pipeline> m_simulationPipeline;
    std::unique_ptr<RHI::Pipeline> m_drawPipeline;
    std::shared_ptr<RHI::Buffer> m_particles;
    std::array<FrameResources, RhiPassResources::frameCount> m_frames;
    std::chrono::steady_clock::time_point m_previousUpdate;
    std::uint32_t m_seed = 1337;
    bool m_resetPending = true;
};
}
