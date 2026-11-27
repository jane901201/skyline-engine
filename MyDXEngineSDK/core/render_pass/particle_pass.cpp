#include "particle_pass.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <stdexcept>
#include <utility>

#include "render_view.h"

namespace Skyline
{
namespace
{
constexpr std::uint32_t threadsPerGroup = 64;

struct Particle
{
    DirectX::XMFLOAT3 position;
    float life;
    DirectX::XMFLOAT3 velocity;
    float padding;
};

struct SimulationConstants
{
    float deltaTime;
    std::uint32_t particleCount;
    std::uint32_t particleCapacity;
    float boundarySize;
    float speed;
    float lifetime;
    std::uint32_t reset;
    std::uint32_t randomSeed;
};

struct DrawConstants
{
    DirectX::XMFLOAT4X4 viewProjection;
    DirectX::XMFLOAT3 cameraRight;
    float particleSize;
    DirectX::XMFLOAT3 cameraUp;
    float padding;
    DirectX::XMFLOAT4 color;
};

static_assert(sizeof(Particle) == 32, "Particle must match particle_common.hlsli.");
static_assert(sizeof(SimulationConstants) == 32, "SimulationConstants must match particle_compute.hlsl.");
static_assert(sizeof(DrawConstants) == 112, "DrawConstants must match particle_render.hlsl.");
} // namespace

ParticlePass::ParticlePass(const ParticleSettings& settings)
{
    setSettings(settings);
}

void ParticlePass::setSettings(const ParticleSettings& settings)
{
    if (settings.count == 0 || settings.count > ParticleSettings::capacity)
        throw std::invalid_argument("ParticlePass: Particle count must be in [1, 100000].");
    if (!std::isfinite(settings.boundarySize) || settings.boundarySize <= 0.0f ||
        !std::isfinite(settings.speed) || settings.speed < 0.0f ||
        !std::isfinite(settings.lifetime) || settings.lifetime <= 0.0f ||
        !std::isfinite(settings.size) || settings.size <= 0.0f)
        throw std::invalid_argument("ParticlePass: Boundary, lifetime and size must be finite and positive. Speed must be finite and nonnegative.");
    const auto& color = settings.color;
    if (!std::isfinite(color.x) || color.x < 0.0f || !std::isfinite(color.y) || color.y < 0.0f ||
        !std::isfinite(color.z) || color.z < 0.0f || !std::isfinite(color.w) || color.w < 0.0f || color.w > 1.0f)
        throw std::invalid_argument("ParticlePass: RGB must be finite and nonnegative. Alpha must be in [0, 1].");
    m_settings = settings;
}

void ParticlePass::reset() noexcept
{
    ++m_seed;
    m_resetPending = true;
}

std::uint32_t ParticlePass::dispatchGroupCount() const noexcept
{
    const auto count = m_resetPending ? ParticleSettings::capacity : m_settings.count;
    return (count + threadsPerGroup - 1) / threadsPerGroup;
}

void ParticlePass::init(const PassInitContext& context)
{
    using namespace RHI;
    if (m_particles)
        throw std::logic_error("ParticlePass: The pass is already initialized.");
    if (context.attachments.colorCount != 1 || context.attachments.depthFormat == Format::Unknown)
        throw std::invalid_argument("ParticlePass: One color target and a depth target are required.");

    auto& device = context.device;
    BindingLayoutDesc simulationLayoutDesc;
    simulationLayoutDesc.debugName = "Particle simulation layout";
    simulationLayoutDesc.allowVertexInput = false;
    simulationLayoutDesc.constantBuffers = {{0}};
    simulationLayoutDesc.resources = {{BindingType::StorageResource, 0, 1}};
    auto simulationLayout = device.createBindingLayout(simulationLayoutDesc);
    auto computeShader = device.createShader({"assets/shaders/particle_compute.hlsl", "CSMain", ShaderStage::Compute});
    m_simulationPipeline = device.createComputePipeline({"Particle simulation", computeShader.get(), simulationLayout.get()});

    BindingLayoutDesc drawLayoutDesc;
    drawLayoutDesc.debugName = "Particle draw layout";
    drawLayoutDesc.allowVertexInput = false;
    drawLayoutDesc.constantBuffers = {{0}};
    drawLayoutDesc.resources = {{BindingType::SampledResource, 0, 1}};
    auto drawLayout = device.createBindingLayout(drawLayoutDesc);
    auto vertexShader = device.createShader({"assets/shaders/particle_render.hlsl", "VSMain", ShaderStage::Vertex});
    auto pixelShader = device.createShader({"assets/shaders/particle_render.hlsl", "PSMain", ShaderStage::Pixel});
    auto drawDesc = GraphicsPipelineDesc::fullscreen();
    drawDesc.debugName = "Particle billboards";
    drawDesc.vertexShader = vertexShader.get();
    drawDesc.pixelShader = pixelShader.get();
    drawDesc.bindingLayout = drawLayout.get();
    drawDesc.attachments = context.attachments;
    drawDesc.blend[0] = BlendDesc::alpha();
    drawDesc.depth.test = true;
    m_drawPipeline = device.createGraphicsPipeline(drawDesc);

    constexpr auto bufferSize = sizeof(Particle) * ParticleSettings::capacity;
    auto particles = device.createBuffer({bufferSize, BufferUsage::Storage | BufferUsage::Sampled,
                                          MemoryType::Gpu, ResourceState::Storage});
    auto storage = device.createBufferView(particles, {BindingType::StorageResource, 0, bufferSize, sizeof(Particle)});
    auto sampled = device.createBufferView(particles, {BindingType::SampledResource, 0, bufferSize, sizeof(Particle)});
    for (auto& frame : m_frames)
    {
        frame.simulationConstants = device.createBuffer({sizeof(SimulationConstants), BufferUsage::Constant,
                                                        MemoryType::Upload, ResourceState::GenericRead});
        auto simulationConstants = device.createBufferView(frame.simulationConstants,
            {BindingType::ConstantBuffer, 0, sizeof(SimulationConstants)});
        frame.simulationBindings = device.createBindingSet({simulationLayout.get(), {{0, 0, simulationConstants}, {0, 0, storage}}});

        frame.drawConstants = device.createBuffer({sizeof(DrawConstants), BufferUsage::Constant,
                                                  MemoryType::Upload, ResourceState::GenericRead});
        auto drawConstants = device.createBufferView(frame.drawConstants,
            {BindingType::ConstantBuffer, 0, sizeof(DrawConstants)});
        frame.drawBindings = device.createBindingSet({drawLayout.get(), {{0, 0, drawConstants}, {0, 0, sampled}}});
    }
    m_particles = std::move(particles);
    m_previousUpdate = std::chrono::steady_clock::now();
}

void ParticlePass::simulate(RHI::CommandContext& commands, std::uint32_t frameIndex, float deltaTime)
{
    using namespace RHI;
    const auto& frame = m_frames.at(frameIndex);
    const SimulationConstants constants{deltaTime, m_settings.count, ParticleSettings::capacity, m_settings.boundarySize,
                                        m_settings.speed, m_settings.lifetime, m_resetPending ? 1u : 0u, m_seed};
    frame.simulationConstants->write(0, std::as_bytes(std::span{&constants, 1}));
    commands.transition(*m_particles, ResourceState::Storage);
    commands.setPipeline(*m_simulationPipeline);
    commands.setBindingSet(*frame.simulationBindings);
    commands.dispatch(dispatchGroupCount(), 1, 1);
    m_resetPending = false;
}

void ParticlePass::draw(RHI::CommandContext& commands, std::uint32_t frameIndex, const RenderView& view)
{
    const auto& frame = m_frames.at(frameIndex);
    const auto& camera = view.view;
    // 視圖矩陣的前兩欄分別是世界空間中的相機右向量和上向量。
    const DrawConstants constants{(camera * view.projection).mat, {camera._11, camera._21, camera._31}, m_settings.size,
                                  {camera._12, camera._22, camera._32}, 0.0f, m_settings.color};
    frame.drawConstants->write(0, std::as_bytes(std::span{&constants, 1}));
    commands.transition(*m_particles, RHI::ResourceState::ShaderRead);
    commands.setPipeline(*m_drawPipeline);
    commands.setBindingSet(*frame.drawBindings);
    commands.draw(6, m_settings.count);
}

void ParticlePass::addPasses(RenderGraph& graph, const RenderFrameResources& frame)
{
    struct PassData {};
    // Render Graph 只追蹤貼圖，跨影格粒子緩衝區由模擬與繪製階段直接轉換狀態。
    graph.addPass<PassData>("Simulate particles", [](RenderGraphBuilder&, PassData&) {},
        [this](const PassData&, RenderGraphContext& context) {
            const auto now = std::chrono::steady_clock::now();
            const float deltaTime = (std::min)(std::chrono::duration<float>(now - m_previousUpdate).count(), 0.05f);
            simulate(context.commands, context.frameIndex, deltaTime);
            m_previousUpdate = now;
        });
    graph.addPass<PassData>("Draw particles",
        [&frame](RenderGraphBuilder& builder, PassData&) {
            builder.setColorTarget(frame.sceneColor);
            builder.setDepthTarget(frame.sceneDepth, RenderGraphDepthAccess::ReadOnly);
        },
        [this, view = frame.view](const PassData&, RenderGraphContext& context) {
            draw(context.commands, context.frameIndex, view);
        });
}
} // namespace Skyline
