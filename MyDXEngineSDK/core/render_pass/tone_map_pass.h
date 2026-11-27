#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "render_pass.h"
#include "rhi_pass_resources.h"

/// 色調映射曲線；數值必須與 shaders/post/tone_map.hlsl 的分支一致
enum class ToneMapOperator : std::uint32_t
{
    /// 直接輸出 HDR 值，寫入 UNORM Back Buffer 時超過 1 的部分被截斷
    None = 0,
    /// 1 - exp(-color * exposure)，與雲層原本的色調壓縮相同
    Exponential = 1,
    /// color / (color + 1)，與 light.hlsl 原本的 Reinhard 相同
    Reinhard = 2
};

struct ToneMapSettings
{
    ToneMapOperator toneOperator = ToneMapOperator::None;
    float exposure = 1.0f;
    bool applyGamma = false;
    float gamma = 2.2f;
};

/// 把 HDR 場景顏色映射到 Back Buffer 的最後一個 Pass；所有色調映射與 Gamma 校正集中在此
class SKYLINE_API ToneMapPass final : public RenderPass
{
  public:
    explicit ToneMapPass(const ToneMapSettings& settings);

    void setSettings(const ToneMapSettings& settings);
    [[nodiscard]] const ToneMapSettings& getSettings() const noexcept
    {
        return m_settings;
    }

    /// context.attachments 必須是 Back Buffer 的附件配置
    void init(const PassInitContext& context) override;
    void addPasses(Skyline::RenderGraph& graph, const Skyline::RenderFrameResources& frame) override;

  private:
    struct ToneMapConstants
    {
        std::uint32_t toneOperator;
        float exposure;
        std::uint32_t applyGamma;
        float inverseGamma;
    };

    static_assert(sizeof(ToneMapConstants) == 16, "ToneMapConstants must match the HLSL constant-buffer layout.");

    // 綁定組包含場景顏色的 SRV；Render Graph 換了貼圖實體（例如視窗縮放）時才重建
    struct FrameBinding
    {
        const Skyline::RHI::Texture* source = nullptr;
        std::unique_ptr<Skyline::RHI::BindingSet> bindings;
    };

    Skyline::RHI::Device* m_device = nullptr;
    std::unique_ptr<Skyline::RHI::BindingLayout> m_layout;
    std::unique_ptr<Skyline::RHI::Pipeline> m_pipeline;
    std::array<std::shared_ptr<Skyline::RHI::Buffer>, Skyline::RhiPassResources::frameCount> m_constants;
    std::array<FrameBinding, Skyline::RhiPassResources::frameCount> m_bindings;
    ToneMapSettings m_settings;
};
