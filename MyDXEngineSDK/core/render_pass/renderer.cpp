#include "renderer.h"

#include <cmath>
#include <stdexcept>

#include "cloud_pass.h"
#include "common_pass.h"
#include "decal_pass.h"
#include "deferred_lighting_pass.h"
#include "graphics_engine.h"
#include "imgui_overlay_pass.h"
#include "light_pass.h"
#include "mountain_pass.h"
#include "render_context.h"
#include "render_graph/render_graph.h"
#include "render_pass.h"
#include "render_view.h"
#include "scene/camera.h"
#include "scene_renderer.h"
#include "tone_map_pass.h"

#ifdef SKYLINE_ENABLE_TRACY
#include <tracy/Tracy.hpp>
#endif

namespace
{
// 驗證雲層設定是否符合 Renderer 所要求的有效範圍
void validateCloudSettings(const CloudSettings& settings)
{
    // 雲朵數量不可為零
    if (settings.cloudCount == 0)
        // 參數無效時直接拋出例外
        throw std::invalid_argument("Renderer: Cloud count must be greater than zero.");

    // 高度必須是有限值，且雲層底部必須低於頂部
    if (!std::isfinite(settings.bottomHeight) || !std::isfinite(settings.topHeight) ||
        settings.bottomHeight >= settings.topHeight)
        throw std::invalid_argument("Renderer: Cloud bottom height must be lower than the top height.");

    // 每個雲層 Cell 的尺寸必須大於零且不可為 NaN 或 Infinity
    if (!std::isfinite(settings.cellSize) || settings.cellSize <= 0.0f)
        throw std::invalid_argument("Renderer: Cloud cell size must be finite and greater than zero.");

    // 密度縮放值不可為負數
    if (!std::isfinite(settings.densityScale) || settings.densityScale < 0.0f)
        throw std::invalid_argument("Renderer: Cloud density scale must be finite and non-negative.");

    // 移動速度必須是有限數值
    if (!std::isfinite(settings.speed))
        throw std::invalid_argument("Renderer: Cloud speed must be finite.");

    // Ray March 至少需要執行一次取樣
    if (settings.rayMarchSteps == 0)
        throw std::invalid_argument("Renderer: Cloud ray-march steps must be greater than zero.");

    // 消光係數不可為負數
    if (!std::isfinite(settings.extinction) || settings.extinction < 0.0f)
        throw std::invalid_argument("Renderer: Cloud extinction must be finite and non-negative.");

    // 雲朵 RGB 色彩分量必須是有限且非負數值
    if (!std::isfinite(settings.color.x) || !std::isfinite(settings.color.y) || !std::isfinite(settings.color.z) ||
        settings.color.x < 0.0f || settings.color.y < 0.0f || settings.color.z < 0.0f)
        throw std::invalid_argument("Renderer: Cloud color components must be finite and non-negative.");

    // Coverage 使用 0 到 1 表示雲層覆蓋程度
    if (!std::isfinite(settings.coverage) || settings.coverage < 0.0f || settings.coverage > 1.0f)
        throw std::invalid_argument("Renderer: Cloud coverage must be between zero and one.");

    // 額外的雲密度倍率不可為負數
    if (!std::isfinite(settings.densityMultiplier) || settings.densityMultiplier < 0.0f)
        throw std::invalid_argument("Renderer: Cloud density multiplier must be finite and non-negative.");

    // Base Noise 與 Detail Noise 的取樣尺度都必須大於零
    if (!std::isfinite(settings.baseNoiseScale) || settings.baseNoiseScale <= 0.0f ||
        !std::isfinite(settings.detailNoiseScale) || settings.detailNoiseScale <= 0.0f)
        throw std::invalid_argument("Renderer: Cloud noise scales must be finite and greater than zero.");

    // Detail Noise 的侵蝕強度不可為負數
    if (!std::isfinite(settings.detailErosion) || settings.detailErosion < 0.0f)
        throw std::invalid_argument("Renderer: Cloud detail erosion must be finite and non-negative.");

    // 雲層上下邊界的 Fade 距離皆必須大於零
    if (!std::isfinite(settings.bottomFadeDistance) || settings.bottomFadeDistance <= 0.0f ||
        !std::isfinite(settings.topFadeDistance) || settings.topFadeDistance <= 0.0f)
        throw std::invalid_argument("Renderer: Cloud fade distances must be finite and greater than zero.");

    // 光線在雲層中的吸收係數不可為負數
    if (!std::isfinite(settings.lightAbsorption) || settings.lightAbsorption < 0.0f)
        throw std::invalid_argument("Renderer: Cloud light absorption must be finite and non-negative.");

    // Noise 疊加次數限制在 1 到 8 次之間
    if (settings.noiseIterations == 0 || settings.noiseIterations > 8)
        throw std::invalid_argument("Renderer: Cloud noise iterations must be between one and eight.");

    // 光照 Ray March 次數限制在 1 到 16 次之間
    if (settings.lightMarchSteps == 0 || settings.lightMarchSteps > 16)
        throw std::invalid_argument("Renderer: Cloud light-march steps must be between one and sixteen.");

    // 每次光照 Ray March 的步進距離必須大於零
    if (!std::isfinite(settings.lightStepSize) || settings.lightStepSize <= 0.0f)
        throw std::invalid_argument("Renderer: Cloud light step size must be finite and greater than zero.");

    // 太陽方向向量各分量必須有效，且向量長度不可為零
    if (!std::isfinite(settings.sunDirection.x) || !std::isfinite(settings.sunDirection.y) ||
        !std::isfinite(settings.sunDirection.z) || settings.sunDirection.LengthSq() <= 0.0f)
        throw std::invalid_argument("Renderer: Cloud sun direction must be finite and non-zero.");

    // 太陽光強度與 RGB 色彩皆必須是有限且非負數值
    if (!std::isfinite(settings.sunIntensity) || settings.sunIntensity < 0.0f || !std::isfinite(settings.sunColor.x) ||
        !std::isfinite(settings.sunColor.y) || !std::isfinite(settings.sunColor.z) || settings.sunColor.x < 0.0f ||
        settings.sunColor.y < 0.0f || settings.sunColor.z < 0.0f)
        throw std::invalid_argument("Renderer: Cloud sun lighting values must be finite and non-negative.");

    // 顏色類欄位必須是有限且非負數值
    const auto isValidColor = [](const Vector3& color)
    {
        return std::isfinite(color.x) && std::isfinite(color.y) && std::isfinite(color.z) && color.x >= 0.0f &&
               color.y >= 0.0f && color.z >= 0.0f;
    };

    if (!isValidColor(settings.ambientBottomColor) || !isValidColor(settings.ambientTopColor) ||
        !isValidColor(settings.skyHorizonColor) || !isValidColor(settings.skyZenithColor) ||
        !isValidColor(settings.sunGlowColor) || !isValidColor(settings.mountainColor))
        throw std::invalid_argument("Renderer: Cloud ambient, sky and glow colors must be finite and non-negative.");

    // 覆蓋遮罩寬度、曝光與天空曲線指數作為除數或指數使用，必須大於零
    if (!std::isfinite(settings.coverageSoftness) || settings.coverageSoftness <= 0.0f ||
        !std::isfinite(settings.exposure) || settings.exposure <= 0.0f ||
        !std::isfinite(settings.skyGradientExponent) || settings.skyGradientExponent <= 0.0f ||
        !std::isfinite(settings.sunGlowSharpness) || settings.sunGlowSharpness <= 0.0f)
        throw std::invalid_argument(
            "Renderer: Cloud coverage softness, exposure, sky exponent and glow sharpness must be greater than zero.");

    // 強度與衰減類欄位不可為負數
    if (!std::isfinite(settings.lightFacingStrength) || settings.lightFacingStrength < 0.0f ||
        !std::isfinite(settings.sunGlowIntensity) || settings.sunGlowIntensity < 0.0f ||
        !std::isfinite(settings.sunGlowHeightFalloff) || settings.sunGlowHeightFalloff < 0.0f ||
        !std::isfinite(settings.mountainHeight) || settings.mountainHeight < 0.0f ||
        !std::isfinite(settings.mountainSeed))
        throw std::invalid_argument(
            "Renderer: Cloud light-facing strength and sun glow values must be finite and non-negative.");

    // 相機位置與目標重疊時無法建立 View Matrix
    const Vector3 cameraOffset{settings.cameraTarget.x - settings.cameraPosition.x,
                               settings.cameraTarget.y - settings.cameraPosition.y,
                               settings.cameraTarget.z - settings.cameraPosition.z};
    if (!std::isfinite(cameraOffset.x) || !std::isfinite(cameraOffset.y) || !std::isfinite(cameraOffset.z) ||
        cameraOffset.LengthSq() <= 0.0f)
        throw std::invalid_argument("Renderer: Cloud camera position and target must be finite and distinct.");
}
} // namespace

// 保存 GraphicsEngine 的參考供 Renderer 後續使用
Renderer::Renderer(GraphicsEngine& graphics_engine) : m_graphicsEngine(graphics_engine)
{
    // Renderer 建立前必須確認 D3D12 Device 已完成初始化
    (void)m_graphicsEngine.getRhiDevice();
}

// 使用編譯器產生的預設解構行為
Renderer::~Renderer() = default;

// 初始化 Renderer 所需的 Root Signature 與各個 Render Pass
void Renderer::init()
{
    init(Skyline::RenderingPath::Forward);
}

void Renderer::init(Skyline::RenderingPath path)
{
    // 防止同一個 Renderer 被重複初始化
    if (m_initialized)
        throw std::logic_error("Renderer: Renderer is already initialized.");

    // 在建立 GPU 資源前先確認目前雲層設定合法
    validateCloudSettings(m_cloudSettings);
    const bool deferred = path == Skyline::RenderingPath::Deferred;
    if (deferred)
    {
        if (m_sceneRenderer == nullptr)
            throw std::logic_error("Renderer: Set a SceneRenderer before initializing the deferred path.");
        m_sceneRenderer->validateDeferredSetup();
    }

    m_passes.clear();
    m_lightPass.reset();
    m_deferredLightingPass.reset();

    auto& device = m_graphicsEngine.getRhiDevice();
    m_bindingLayout = device.createBindingLayout(Skyline::RHI::BindingLayoutDesc::scene());
    m_texturePool = std::make_unique<Skyline::RenderGraphTexturePool>(device);

    // 環境階段繪製到 HDR 場景顏色與深度，最後由 ToneMapPass 寫入 Back Buffer
    const auto width = m_graphicsEngine.getFrameBufferWidth();
    const auto height = m_graphicsEngine.GetFrameBufferHeight();
    PassInitContext initContext{device, sceneAttachmentLayout(), width, height};
    PassInitContext backBufferContext{device, m_graphicsEngine.getBackBufferLayout(), width, height};

    m_decalPass = std::make_unique<Skyline::DecalPass>();
    m_decalPass->init(initContext);

    m_commonPass = std::make_unique<CommonPass>(m_cloudSettings);
    m_commonPass->init(initContext);

    if (deferred)
    {
        m_deferredLightingPass = std::make_unique<Skyline::DeferredLightingPass>();
        m_deferredLightingPass->init(initContext);
    }
    else
    {
        m_lightPass = std::make_unique<LightPass>(m_cloudSettings);
        m_lightPass->init(initContext);
    }

    // 建立負責實際繪製體積雲的 Cloud Pass
    auto cloudPass = std::make_unique<CloudPass>(m_cloudSettings);

    // 保存非擁有型指標，供執行期間更新 Cloud Pass 設定
    m_cloudPass = cloudPass.get();

    // 初始化 Cloud Pass
    cloudPass->init(initContext);

    // 將 Cloud Pass 加入執行佇列
    m_passes.push_back(std::move(cloudPass));

    // 山脈必須在雲層之後繪製，剪影才會蓋在遠方的雲上
    auto mountainPass = std::make_unique<MountainPass>(m_cloudSettings);

    // 保存非擁有型指標，供執行期間更新 Mountain Pass 設定
    m_mountainPass = mountainPass.get();

    // 初始化 Mountain Pass
    mountainPass->init(initContext);

    // 將 Mountain Pass 加入執行佇列
    m_passes.push_back(std::move(mountainPass));

    if (m_particleSettings)
    {
        auto particlePass = std::make_unique<Skyline::ParticlePass>(*m_particleSettings);
        particlePass->init(initContext);
        m_passes.push_back(std::move(particlePass));
    }

    // 色調映射將 HDR 場景顏色寫入 Back Buffer，供後續疊加介面使用。
    auto toneMapPass = std::make_unique<ToneMapPass>(m_toneMapSettings);
    m_toneMapPass = toneMapPass.get();
    toneMapPass->init(backBufferContext);
    m_passes.push_back(std::move(toneMapPass));

    // 標記 Renderer 已成功完成初始化
    m_initialized = true;
}

Skyline::RHI::AttachmentLayout Renderer::sceneAttachmentLayout()
{
    return Skyline::sceneAttachmentLayout();
}

void Renderer::setSceneRenderer(Skyline::SceneRenderer* sceneRenderer)
{
    if (m_initialized && m_deferredLightingPass)
    {
        if (sceneRenderer == nullptr)
            throw std::invalid_argument("Renderer: The deferred path requires a SceneRenderer.");
        sceneRenderer->validateDeferredSetup();
    }
    m_sceneRenderer = sceneRenderer;
}

void Renderer::setImGuiOverlay(const Skyline::ImGuiOverlayPass* overlay) noexcept
{
    m_imguiOverlay = overlay;
}

void Renderer::setCamera(const Skyline::Camera* camera, const Matrix& worldToEnvironment)
{
    m_camera = camera;
    m_worldToEnvironment = worldToEnvironment;
}

void Renderer::setToneMapSettings(const ToneMapSettings& settings)
{
    // 先建立暫存物件以沿用 ToneMapPass 的驗證，初始化前也能拒絕不合法的設定
    ToneMapPass validator(settings);
    m_toneMapSettings = settings;
    if (m_initialized)
        m_toneMapPass->setSettings(settings);
}

const ToneMapSettings& Renderer::getToneMapSettings() const
{
    return m_toneMapSettings;
}

void Renderer::enableParticles(const Skyline::ParticleSettings& settings)
{
    if (m_initialized)
        throw std::logic_error("Renderer: Enable particles before init().");
    m_particleSettings = settings;
}

Skyline::RenderView Renderer::buildView(std::uint32_t width, std::uint32_t height) const
{
    Skyline::RenderView view;
    view.width = width;
    view.height = height;
    const Skyline::Camera* camera = m_deferredLightingPass ? &m_sceneRenderer->GetCamera() : m_camera;
    if (camera != nullptr)
    {
        view.view = camera->ViewMatrix();
        view.projection = camera->ProjectionMatrix();
        view.position = camera->transform.position;
        view.worldToEnvironment = m_worldToEnvironment;
        return view;
    }

    // 沒有場景攝影機時沿用 CloudSettings 的相機（世界本身就是 Z 軸朝上）
    const float aspectRatio = static_cast<float>(width) / static_cast<float>(height);
    view.view.MakeLookAt(m_cloudSettings.cameraPosition, m_cloudSettings.cameraTarget, CloudscapeCamera::up);
    view.projection.MakeProjectionMatrix(Math::PI / 3.0f, aspectRatio, 0.1f, 1000.0f);
    view.position = m_cloudSettings.cameraPosition;
    return view;
}

// 依照 Render Pass 順序把本影格的工作登記到 Render Graph 後一次執行
void Renderer::render()
{
#ifdef SKYLINE_ENABLE_TRACY
    ZoneScoped;
#endif
    if (!m_initialized)
        throw std::logic_error("Renderer: Call init() before render().");

    auto& frame = m_graphicsEngine.getRhiFrame();
    const auto width = frame.width();
    const auto height = frame.height();
    // 視窗縮到最小時沒有可繪製的範圍
    if (width == 0 || height == 0)
        return;

    using namespace Skyline;
    RenderGraph graph(*m_texturePool);
    RenderFrameResources resources;
    resources.view = buildView(width, height);
    resources.sceneColor = graph.createTexture(
        {"Scene color", width, height, sceneColorFormat, RHI::TextureUsage::RenderTarget | RHI::TextureUsage::Sampled});
    resources.sceneDepth = graph.createTexture(
        {"Scene depth", width, height, sceneDepthFormat, RHI::TextureUsage::DepthStencil | RHI::TextureUsage::Sampled});
    resources.backBuffer = graph.importBackBuffer(width, height);

    struct ClearData
    {
    };
    graph.addPass<ClearData>(
        "Clear scene",
        [&resources, this](RenderGraphBuilder& builder, ClearData&) {
            // 與 RHI 建立貼圖時的最佳化清除值（全 0）一致；Alpha 不參與色調映射
            builder.setColorTarget(resources.sceneColor, std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f});
            if (!m_deferredLightingPass)
                builder.setDepthTarget(resources.sceneDepth, RenderGraphDepthAccess::Write, 1.0f);
        },
        [](const ClearData&, RenderGraphContext&) {});

    if (m_deferredLightingPass)
    {
        const auto buffers = m_sceneRenderer->addGBufferPass(graph, resources);
        m_commonPass->addPasses(graph, resources);
        m_deferredLightingPass->addPass(graph, resources, buffers, m_sceneRenderer->GetLighting(), m_cloudSettings);
        m_sceneRenderer->addDecals(graph, resources, *m_decalPass);
    }
    else
    {
        if (m_sceneRenderer != nullptr)
        {
            m_sceneRenderer->addPasses(graph, resources);
            m_sceneRenderer->addDecals(graph, resources, *m_decalPass);
        }
        m_commonPass->addPasses(graph, resources);
        m_lightPass->addPasses(graph, resources);
    }

    for (const auto& pass : m_passes)
        pass->addPasses(graph, resources);

    if (m_imguiOverlay != nullptr)
        m_imguiOverlay->addPass(graph, resources.backBuffer);

    graph.execute(frame.commands(), frame.frameIndex());
}

// 更新完整的雲層設定
void Renderer::setCloudSettings(const CloudSettings& settings)
{
    // 套用設定前先檢查所有欄位是否合法
    validateCloudSettings(settings);

    // Cloud Count 會決定 GPU Buffer 大小，因此初始化後禁止變更
    if (m_initialized && settings.cloudCount != m_cloudSettings.cloudCount)
        throw std::logic_error(
            "Renderer: Cloud count cannot change after initialization because it determines the GPU buffer size.");

    // 保存新的雲層設定
    m_cloudSettings = settings;

    // Renderer 已初始化時同步更新現有 Render Pass
    if (m_initialized)
    {
        // 更新 Common Pass 使用的天空與相機設定
        m_commonPass->setSettings(m_cloudSettings);

        // 更新 Light Pass 使用的設定
        if (m_lightPass)
            m_lightPass->setSettings(m_cloudSettings);

        // 更新 Cloud Pass 使用的設定
        m_cloudPass->setSettings(m_cloudSettings);

        // 更新 Mountain Pass 使用的設定
        m_mountainPass->setSettings(m_cloudSettings);
    }
}

// 取得目前完整的雲層設定
const CloudSettings& Renderer::getCloudSettings() const
{
    return m_cloudSettings;
}

// 更新雲朵數量
void Renderer::setCloudCount(std::uint32_t cloudCount)
{
    // 先複製目前設定，避免只修改單一欄位時遺失其他參數
    CloudSettings settings = m_cloudSettings;

    settings.cloudCount = cloudCount;

    // 統一透過 setCloudSettings 執行驗證與同步
    setCloudSettings(settings);
}

std::uint32_t Renderer::getCloudCount() const
{
    return m_cloudSettings.cloudCount;
}

// 更新雲層底部高度
void Renderer::setCloudBottomHeight(float bottomHeight)
{
    CloudSettings settings = m_cloudSettings;

    settings.bottomHeight = bottomHeight;

    setCloudSettings(settings);
}

float Renderer::getCloudBottomHeight() const
{
    return m_cloudSettings.bottomHeight;
}

// 更新雲層頂部高度
void Renderer::setCloudTopHeight(float topHeight)
{
    CloudSettings settings = m_cloudSettings;

    settings.topHeight = topHeight;

    setCloudSettings(settings);
}

float Renderer::getCloudTopHeight() const
{
    return m_cloudSettings.topHeight;
}

// 更新每個雲層 Cell 的世界空間尺寸
void Renderer::setCloudCellSize(float cellSize)
{
    CloudSettings settings = m_cloudSettings;

    settings.cellSize = cellSize;

    setCloudSettings(settings);
}

float Renderer::getCloudCellSize() const
{
    return m_cloudSettings.cellSize;
}

// 更新雲層整體密度縮放值
void Renderer::setCloudDensityScale(float densityScale)
{
    CloudSettings settings = m_cloudSettings;

    settings.densityScale = densityScale;

    setCloudSettings(settings);
}

float Renderer::getCloudDensityScale() const
{
    return m_cloudSettings.densityScale;
}

// 更新雲層移動速度
void Renderer::setCloudSpeed(float speed)
{
    CloudSettings settings = m_cloudSettings;

    settings.speed = speed;

    setCloudSettings(settings);
}

float Renderer::getCloudSpeed() const
{
    return m_cloudSettings.speed;
}

// 更新主要 Ray March 的取樣次數
void Renderer::setCloudRayMarchSteps(std::uint32_t rayMarchSteps)
{
    CloudSettings settings = m_cloudSettings;

    settings.rayMarchSteps = rayMarchSteps;

    setCloudSettings(settings);
}

std::uint32_t Renderer::getCloudRayMarchSteps() const
{
    return m_cloudSettings.rayMarchSteps;
}

// 更新雲層的消光係數
void Renderer::setCloudExtinction(float extinction)
{
    CloudSettings settings = m_cloudSettings;

    settings.extinction = extinction;

    setCloudSettings(settings);
}

float Renderer::getCloudExtinction() const
{
    return m_cloudSettings.extinction;
}

// 更新雲層本身的 RGB 色彩
void Renderer::setCloudColor(const Vector3& color)
{
    CloudSettings settings = m_cloudSettings;

    settings.color = color;

    setCloudSettings(settings);
}

const Vector3& Renderer::getCloudColor() const
{
    return m_cloudSettings.color;
}

// 更新雲層的覆蓋比例
void Renderer::setCloudCoverage(float coverage)
{
    CloudSettings settings = m_cloudSettings;

    settings.coverage = coverage;

    setCloudSettings(settings);
}

float Renderer::getCloudCoverage() const
{
    return m_cloudSettings.coverage;
}

// 更新最終雲密度倍率
void Renderer::setCloudDensityMultiplier(float densityMultiplier)
{
    CloudSettings settings = m_cloudSettings;

    settings.densityMultiplier = densityMultiplier;

    setCloudSettings(settings);
}

float Renderer::getCloudDensityMultiplier() const
{
    return m_cloudSettings.densityMultiplier;
}

// 更新 Base Noise 的取樣尺度
void Renderer::setCloudBaseNoiseScale(float baseNoiseScale)
{
    CloudSettings settings = m_cloudSettings;

    settings.baseNoiseScale = baseNoiseScale;

    setCloudSettings(settings);
}

float Renderer::getCloudBaseNoiseScale() const
{
    return m_cloudSettings.baseNoiseScale;
}

// 更新 Detail Noise 的取樣尺度
void Renderer::setCloudDetailNoiseScale(float detailNoiseScale)
{
    CloudSettings settings = m_cloudSettings;

    settings.detailNoiseScale = detailNoiseScale;

    setCloudSettings(settings);
}

float Renderer::getCloudDetailNoiseScale() const
{
    return m_cloudSettings.detailNoiseScale;
}

// 更新 Detail Noise 對雲朵形狀的侵蝕強度
void Renderer::setCloudDetailErosion(float detailErosion)
{
    CloudSettings settings = m_cloudSettings;

    settings.detailErosion = detailErosion;

    setCloudSettings(settings);
}

float Renderer::getCloudDetailErosion() const
{
    return m_cloudSettings.detailErosion;
}

// 更新 Noise 疊加迭代次數
void Renderer::setCloudNoiseIterations(std::uint32_t noiseIterations)
{
    CloudSettings settings = m_cloudSettings;

    settings.noiseIterations = noiseIterations;

    setCloudSettings(settings);
}

std::uint32_t Renderer::getCloudNoiseIterations() const
{
    return m_cloudSettings.noiseIterations;
}

// 更新雲層光照 Ray March 的取樣次數
void Renderer::setCloudLightMarchSteps(std::uint32_t lightMarchSteps)
{
    CloudSettings settings = m_cloudSettings;

    settings.lightMarchSteps = lightMarchSteps;

    setCloudSettings(settings);
}

std::uint32_t Renderer::getCloudLightMarchSteps() const
{
    return m_cloudSettings.lightMarchSteps;
}
