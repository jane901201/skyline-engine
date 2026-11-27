#pragma once
#include "skyline_api.h"

#include <memory>
#include <optional>
#include <vector>

#include "common.h"
#include "math/matrix.h"
#include "particle_pass.h"
#include "root_signature.h"
#include "rhi/binding.h"
#include "rhi/pipeline.h"
#include "tone_map_pass.h"

class CloudPass;
class CommonPass;
class GraphicsEngine;
class LightPass;
class MountainPass;
class RenderPass;

namespace Skyline
{
class Camera;
class DecalPass;
class DeferredLightingPass;
class ImGuiOverlayPass;
class RenderGraphTexturePool;
class SceneRenderer;
struct RenderView;

enum class RenderingPath { Forward, Deferred };
}

class SKYLINE_API Renderer
{
  public:
    explicit Renderer(GraphicsEngine& graphicsEngine);
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void init();
    /// 延遲路徑需要先設定啟用 G-buffer 的 SceneRenderer、場景與攝影機。
    void init(Skyline::RenderingPath path);
    /// 每個影格依初始化時選定的渲染路徑建立 Render Graph。
    void render();
    void clearRenderItems();

    /// 交給 setSceneRenderer 的 SceneRenderer 必須以此附件配置初始化（HDR 顏色 + 深度）
    [[nodiscard]] static Skyline::RHI::AttachmentLayout sceneAttachmentLayout();

    /// 設定場景繪製階段；前向路徑可傳 nullptr，只繪製環境。
    void setSceneRenderer(Skyline::SceneRenderer* sceneRenderer);

    /// 設定色調映射後的 ImGui 疊加階段；呼叫端須維持其生命週期，nullptr 代表停用。
    void setImGuiOverlay(const Skyline::ImGuiOverlayPass* overlay) noexcept;

    /// 前向路徑可指定環境攝影機；延遲路徑以 SceneRenderer 的攝影機為準。
    /// worldToEnvironment 把世界空間旋轉到天空與雲層使用的 Z 軸朝上空間（Y 軸朝上的世界使用 Skyline::environmentFromYUpWorld()）
    void setCamera(const Skyline::Camera* camera, const Matrix& worldToEnvironment);

    void setToneMapSettings(const ToneMapSettings& settings);
    [[nodiscard]] const ToneMapSettings& getToneMapSettings() const;
    /// 在 init() 前啟用粒子模擬，並設定粒子數量與外觀。
    void enableParticles(const Skyline::ParticleSettings& settings = {});

    void setCloudSettings(const CloudSettings& settings);
    const CloudSettings& getCloudSettings() const;

    void setCloudCount(std::uint32_t cloudCount);
    std::uint32_t getCloudCount() const;
    void setCloudBottomHeight(float bottomHeight);
    float getCloudBottomHeight() const;
    void setCloudTopHeight(float topHeight);
    float getCloudTopHeight() const;
    void setCloudCellSize(float cellSize);
    float getCloudCellSize() const;
    void setCloudDensityScale(float densityScale);
    float getCloudDensityScale() const;
    void setCloudSpeed(float speed);
    float getCloudSpeed() const;
    void setCloudRayMarchSteps(std::uint32_t rayMarchSteps);
    std::uint32_t getCloudRayMarchSteps() const;
    void setCloudExtinction(float extinction);
    float getCloudExtinction() const;
    void setCloudColor(const Vector3& color);
    const Vector3& getCloudColor() const;
    void setCloudCoverage(float coverage);
    float getCloudCoverage() const;
    void setCloudDensityMultiplier(float densityMultiplier);
    float getCloudDensityMultiplier() const;
    void setCloudBaseNoiseScale(float baseNoiseScale);
    float getCloudBaseNoiseScale() const;
    void setCloudDetailNoiseScale(float detailNoiseScale);
    float getCloudDetailNoiseScale() const;
    void setCloudDetailErosion(float detailErosion);
    float getCloudDetailErosion() const;
    void setCloudNoiseIterations(std::uint32_t noiseIterations);
    std::uint32_t getCloudNoiseIterations() const;
    void setCloudLightMarchSteps(std::uint32_t lightMarchSteps);
    std::uint32_t getCloudLightMarchSteps() const;

  private:
    [[nodiscard]] Skyline::RenderView buildView(std::uint32_t width, std::uint32_t height) const;

    GraphicsEngine& m_graphicsEngine;
    std::unique_ptr<Skyline::RHI::BindingLayout> m_bindingLayout;
    // 光照後依序登記雲、山、選用的粒子與色調映射。
    std::vector<std::unique_ptr<RenderPass>> m_passes;
    std::unique_ptr<Skyline::RenderGraphTexturePool> m_texturePool;
    std::unique_ptr<Skyline::DecalPass> m_decalPass;
    std::unique_ptr<Skyline::DeferredLightingPass> m_deferredLightingPass;
    CloudSettings m_cloudSettings{};
    ToneMapSettings m_toneMapSettings{};
    std::optional<Skyline::ParticleSettings> m_particleSettings;
    std::unique_ptr<CommonPass> m_commonPass;
    CloudPass* m_cloudPass = nullptr;
    std::unique_ptr<LightPass> m_lightPass;
    MountainPass* m_mountainPass = nullptr;
    ToneMapPass* m_toneMapPass = nullptr;
    Skyline::SceneRenderer* m_sceneRenderer = nullptr;
    const Skyline::ImGuiOverlayPass* m_imguiOverlay = nullptr;
    const Skyline::Camera* m_camera = nullptr;
    Matrix m_worldToEnvironment = Matrix::Identity;
    bool m_initialized = false;
};
