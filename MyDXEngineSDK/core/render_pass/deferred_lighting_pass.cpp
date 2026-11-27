#include "deferred_lighting_pass.h"

#include <span>

#include "common.h"
#include "render_view.h"

namespace Skyline
{
namespace
{
struct LightingConstants
{
    Matrix inverseViewProjection;
    DirectX::XMFLOAT3 cameraPosition;
    float intensity;
    DirectX::XMFLOAT3 direction;
    float inverseWidth;
    DirectX::XMFLOAT3 color;
    float inverseHeight;
    DirectX::XMFLOAT3 sunDirection;
    float sunRadius;
    DirectX::XMFLOAT3 sunColor;
    float sunIntensity;
    DirectX::XMFLOAT3 environmentUp;
    std::uint32_t sunEnabled;
};
static_assert(sizeof(LightingConstants) == 160);
}

void DeferredLightingPass::init(const PassInitContext& context)
{
    using namespace RHI;
    if (context.attachments.colorCount != 1 || context.attachments.samples.count != 1)
        throw std::invalid_argument("DeferredLightingPass: One single-sample color target is required.");
    m_device = &context.device;
    BindingLayoutDesc bindings;
    bindings.debugName = "Deferred lighting layout";
    bindings.allowVertexInput = false;
    bindings.constantBuffers = {{1, 0, ShaderVisibility::Pixel}};
    bindings.resources = {{BindingType::SampledResource, 1, 3}};
    m_layout = m_device->createBindingLayout(bindings);

    constexpr auto shaderPath = "assets/shaders/light.hlsl";
    auto vs = m_device->createShader({shaderPath, "VSDeferred", ShaderStage::Vertex});
    auto ps = m_device->createShader({shaderPath, "PSDeferred", ShaderStage::Pixel});
    auto pipeline = GraphicsPipelineDesc::fullscreen();
    pipeline.debugName = "Deferred lighting";
    pipeline.vertexShader = vs.get();
    pipeline.pixelShader = ps.get();
    pipeline.bindingLayout = m_layout.get();
    pipeline.attachments = context.attachments;
    pipeline.attachments.depthFormat = Format::Unknown;
    // 材質光照以 Alpha 1 取代目標；預乘的太陽顏色與天空混合，並覆寫 Alpha。
    pipeline.blend[0].enabled = true;
    pipeline.blend[0].destinationColor = BlendFactor::InverseSourceAlpha;
    m_pipeline = m_device->createGraphicsPipeline(pipeline);

    for (auto& slot : m_constants)
    {
        slot.buffer = m_device->createBuffer(
            {sizeof(LightingConstants), BufferUsage::Constant, MemoryType::Upload, ResourceState::GenericRead});
        slot.view = m_device->createBufferView(slot.buffer, {BindingType::ConstantBuffer, 0, sizeof(LightingConstants)});
    }
}

void DeferredLightingPass::addPass(RenderGraph& graph, const RenderFrameResources& frame, GBufferResources buffers,
                                   const SceneLighting& lighting)
{
    addPass(graph, frame, buffers, lighting, nullptr);
}

void DeferredLightingPass::addPass(RenderGraph& graph, const RenderFrameResources& frame, GBufferResources buffers,
                                   const SceneLighting& lighting, const CloudSettings& sun)
{
    addPass(graph, frame, buffers, lighting, &sun);
}

void DeferredLightingPass::addPass(RenderGraph& graph, const RenderFrameResources& frame, GBufferResources buffers,
                                   const SceneLighting& lighting, const CloudSettings* sun)
{
    struct PassData
    {
        GBufferResources buffers;
        RenderGraphTexture depth;
        LightingConstants constants{};
    };

    graph.addPass<PassData>(
        "Deferred lighting",
        [&](RenderGraphBuilder& builder, PassData& data) {
            data.buffers = buffers;
            data.depth = frame.sceneDepth;
            data.constants.inverseViewProjection.Inverse(frame.view.view * frame.view.projection);
            data.constants.cameraPosition = frame.view.position.vec;
            data.constants.intensity = lighting.intensity;
            data.constants.direction = lighting.direction.vec;
            data.constants.inverseWidth = 1.0f / static_cast<float>(frame.view.width);
            data.constants.color = lighting.color.vec;
            data.constants.inverseHeight = 1.0f / static_cast<float>(frame.view.height);
            if (sun != nullptr)
            {
                Matrix environmentToWorld;
                environmentToWorld.Inverse(frame.view.worldToEnvironment);
                Vector3 sunDirection = sun->sunDirection;
                Vector3 environmentUp{0.0f, 0.0f, 1.0f};
                environmentToWorld.Apply3x3(sunDirection);
                environmentToWorld.Apply3x3(environmentUp);
                data.constants.sunDirection = sunDirection.vec;
                data.constants.sunRadius = sunDiskRadius;
                data.constants.sunColor = sun->sunColor.vec;
                data.constants.sunIntensity = sun->sunIntensity;
                data.constants.environmentUp = environmentUp.vec;
                data.constants.sunEnabled = 1;
            }
            builder.read(buffers.baseColorMetallic);
            builder.read(buffers.normalRoughness);
            builder.read(data.depth);
            if (sun != nullptr)
                builder.setColorTarget(frame.sceneColor);
            else
                builder.setColorTarget(frame.sceneColor, std::array<float, 4>{});
        },
        [this](const PassData& data, RenderGraphContext& context) {
            const auto& slot = m_constants.at(context.frameIndex);
            slot.buffer->write(0, std::as_bytes(std::span{&data.constants, 1}));
            RHI::BindingSetDesc bindings;
            bindings.layout = m_layout.get();
            bindings.buffers = {{1, 0, slot.view}};
            bindings.textures = {
                {1, 0, m_device->createTextureView(context.texture(data.buffers.baseColorMetallic))},
                {2, 0, m_device->createTextureView(context.texture(data.buffers.normalRoughness))},
                {3, 0, m_device->createTextureView(context.texture(data.depth))}};
            auto set = m_device->createBindingSet(bindings);
            context.commands.setPipeline(*m_pipeline);
            context.commands.setBindingSet(*set);
            context.commands.draw(3);
        });
}
}
