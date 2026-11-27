#include "mountain_pass.h"
#include "cloudscape_camera.h"

#include <span>
#include <stdexcept>

MountainPass::MountainPass(const CloudSettings& settings)
{
    setSettings(settings);
}

void MountainPass::setSettings(const CloudSettings& settings)
{
    m_constants.mountainColor = settings.mountainColor;
    m_constants.mountainHeight = settings.mountainHeight;
    // 遠山與霧氣沿用天空的地平線顏色，讓山腳融入背景
    m_constants.hazeColor = settings.skyHorizonColor;
    m_constants.mountainSeed = settings.mountainSeed;
    m_cameraPosition = settings.cameraPosition;
    m_cameraTarget = settings.cameraTarget;
}

void MountainPass::updateCameraConstants(std::uint32_t width, std::uint32_t height)
{
    const float aspectRatio = static_cast<float>(width) / static_cast<float>(height);

    Matrix view;
    view.MakeLookAt(m_cameraPosition, m_cameraTarget, CloudscapeCamera::up);
    Matrix projection;
    projection.MakeProjectionMatrix(Math::PI / 3.0f, aspectRatio, 0.1f, 1000.0f);

    // 引擎與 HLSL 統一使用 row_major，因此直接上傳反矩陣。
    m_constants.inverseView.Inverse(view);
    m_constants.inverseProjection.Inverse(projection);
}

void MountainPass::init(const PassInitContext& context)
{
    if (context.width == 0 || context.height == 0)
        throw std::runtime_error("MountainPass: Frame-buffer dimensions must be non-zero during initialization.");

    m_rhiVertexShader = context.device.createShader(
        {"assets/shaders/mountain.hlsl", "VSMain", Skyline::RHI::ShaderStage::Vertex});
    m_rhiPixelShader = context.device.createShader(
        {"assets/shaders/mountain.hlsl", "PSMain", Skyline::RHI::ShaderStage::Pixel});

    Skyline::RHI::BindingLayoutDesc bindingDesc;
    bindingDesc.constantBuffers = {{0}};
    auto layout = context.device.createBindingLayout(bindingDesc);

    auto desc = Skyline::RHI::GraphicsPipelineDesc::fullscreen();
    desc.debugName = "MountainPass";
    desc.vertexShader = m_rhiVertexShader.get();
    desc.pixelShader = m_rhiPixelShader.get();
    desc.bindingLayout = layout.get();
    desc.attachments = context.attachments;
    desc.blend[0] = Skyline::RHI::BlendDesc::alpha();
    // 山脈剪影位於無限遠處，被不透明物體遮住的像素不繪製
    desc.depth.test = true;
    desc.depth.write = false;
    desc.depth.compare = Skyline::RHI::CompareOp::LessEqual;
    m_rhiPipeline = context.device.createGraphicsPipeline(desc);

    updateCameraConstants(context.width, context.height);
    m_rhiResources.init(context.device, *layout, sizeof(MountainConstants));
}

void MountainPass::updateViewConstants(const Skyline::EnvironmentView& view)
{
    m_constants.inverseView = view.inverseView;
    m_constants.inverseProjection = view.inverseProjection;
}

void MountainPass::addPasses(Skyline::RenderGraph& graph, const Skyline::RenderFrameResources& frame)
{
    // 高度為零代表此場景不使用山脈
    if (m_constants.mountainHeight <= 0.0f)
        return;

    struct PassData
    {
    };

    graph.addPass<PassData>(
        "Mountains",
        [&frame](Skyline::RenderGraphBuilder& builder, PassData&) {
            builder.setColorTarget(frame.sceneColor);
            builder.setDepthTarget(frame.sceneDepth, Skyline::RenderGraphDepthAccess::ReadOnly);
        },
        [this, view = Skyline::makeEnvironmentView(frame.view)](const PassData&, Skyline::RenderGraphContext& context) {
            updateViewConstants(view);
            m_rhiResources.constants[context.frameIndex]->write(0, std::as_bytes(std::span{&m_constants, 1}));
            context.commands.setPipeline(*m_rhiPipeline);
            context.commands.setBindingSet(*m_rhiResources.bindings[context.frameIndex]);
            context.commands.draw(3);
        });
}

void MountainPass::execute(const PassFrameContext& context)
{
    // 高度為零代表此範例不使用山脈
    if (m_constants.mountainHeight <= 0.0f || context.width == 0 || context.height == 0)
        return;

    const auto frame = context.frameIndex;
    updateCameraConstants(context.width, context.height);
    m_rhiResources.constants[frame]->write(0, std::as_bytes(std::span{&m_constants, 1}));
    context.commands.setPipeline(*m_rhiPipeline);
    context.commands.setBindingSet(*m_rhiResources.bindings[frame]);
    context.commands.draw(3);
}
