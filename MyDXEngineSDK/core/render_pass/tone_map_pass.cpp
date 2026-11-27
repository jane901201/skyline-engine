#include "tone_map_pass.h"

#include <cmath>
#include <span>
#include <stdexcept>

#include "render_view.h"

namespace
{
constexpr const char* toneMapShaderPath = "assets/shaders/post/tone_map.hlsl";

void validateToneMapSettings(const ToneMapSettings& settings)
{
    if (settings.toneOperator != ToneMapOperator::None && settings.toneOperator != ToneMapOperator::Exponential &&
        settings.toneOperator != ToneMapOperator::Reinhard)
        throw std::invalid_argument("ToneMapPass: Unsupported tone-map operator.");
    if (!std::isfinite(settings.exposure) || settings.exposure <= 0.0f)
        throw std::invalid_argument("ToneMapPass: Exposure must be finite and greater than zero.");
    if (!std::isfinite(settings.gamma) || settings.gamma <= 0.0f)
        throw std::invalid_argument("ToneMapPass: Gamma must be finite and greater than zero.");
}
} // namespace

ToneMapPass::ToneMapPass(const ToneMapSettings& settings)
{
    setSettings(settings);
}

void ToneMapPass::setSettings(const ToneMapSettings& settings)
{
    validateToneMapSettings(settings);
    m_settings = settings;
}

void ToneMapPass::init(const PassInitContext& context)
{
    using namespace Skyline::RHI;
    m_device = &context.device;

    BindingLayoutDesc bindingDesc;
    bindingDesc.debugName = "ToneMapPass binding layout";
    bindingDesc.constantBuffers = {{0}};
    bindingDesc.resources = {{BindingType::SampledResource, 0, 1}};
    bindingDesc.allowVertexInput = false;
    m_layout = context.device.createBindingLayout(bindingDesc);

    auto vertexShader = context.device.createShader({toneMapShaderPath, "VSMain", ShaderStage::Vertex});
    auto pixelShader = context.device.createShader({toneMapShaderPath, "PSMain", ShaderStage::Pixel});
    auto desc = GraphicsPipelineDesc::fullscreen();
    desc.debugName = "ToneMapPass";
    desc.vertexShader = vertexShader.get();
    desc.pixelShader = pixelShader.get();
    desc.bindingLayout = m_layout.get();
    desc.attachments = context.attachments;
    m_pipeline = context.device.createGraphicsPipeline(desc);

    for (auto& buffer : m_constants)
        buffer = context.device.createBuffer(
            {sizeof(ToneMapConstants), BufferUsage::Constant, MemoryType::Upload, ResourceState::GenericRead});
}

void ToneMapPass::addPasses(Skyline::RenderGraph& graph, const Skyline::RenderFrameResources& frame)
{
    struct PassData
    {
        Skyline::RenderGraphTexture source;
    };

    graph.addPass<PassData>(
        "Tone map",
        [&frame](Skyline::RenderGraphBuilder& builder, PassData& data) {
            data.source = frame.sceneColor;
            builder.read(frame.sceneColor);
            builder.setColorTarget(frame.backBuffer);
        },
        [this](const PassData& data, Skyline::RenderGraphContext& context) {
            using namespace Skyline::RHI;
            const auto frameIndex = context.frameIndex;
            const auto& source = context.texture(data.source);

            const ToneMapConstants constants{static_cast<std::uint32_t>(m_settings.toneOperator), m_settings.exposure,
                                             m_settings.applyGamma ? 1u : 0u, 1.0f / m_settings.gamma};
            m_constants[frameIndex]->write(0, std::as_bytes(std::span{&constants, 1}));

            FrameBinding& binding = m_bindings[frameIndex];
            if (binding.source != source.get())
            {
                auto constantView = m_device->createBufferView(
                    m_constants[frameIndex], {BindingType::ConstantBuffer, 0, sizeof(ToneMapConstants)});
                auto sourceView = m_device->createTextureView(source, {BindingType::SampledResource});
                BindingSetDesc setDesc;
                setDesc.layout = m_layout.get();
                setDesc.debugName = "ToneMapPass bindings";
                setDesc.buffers = {{0, 0, std::move(constantView)}};
                setDesc.textures = {{0, 0, std::move(sourceView)}};
                binding.bindings = m_device->createBindingSet(setDesc);
                binding.source = source.get();
            }

            context.commands.setPipeline(*m_pipeline);
            context.commands.setBindingSet(*binding.bindings);
            context.commands.draw(3);
        });
}
