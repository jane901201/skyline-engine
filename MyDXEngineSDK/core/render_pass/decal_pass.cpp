#include "decal_pass.h"

#include <cmath>
#include <span>
#include <stdexcept>
#include <utility>

#include "render_view.h"
#include "scene/scene.h"

namespace Skyline
{
namespace
{
struct DecalConstants
{
    Matrix inverseViewProjection;
    Matrix worldToDecalClip;
    float inverseWidth;
    float inverseHeight;
    float viewportX;
    float viewportY;
};
static_assert(sizeof(DecalConstants) == 144);
constexpr std::uint64_t constantStride = 256;
}

DecalPass::DecalPass(std::shared_ptr<RHI::Texture> decal) : m_decal(std::move(decal))
{
    if (!m_decal || !RHI::hasUsage(m_decal->description().usage, RHI::TextureUsage::Sampled))
        throw std::invalid_argument("DecalPass: A sampled decal texture is required.");
}

void DecalPass::init(const PassInitContext& context)
{
    using namespace RHI;
    if (context.attachments.colorCount != 1 || context.attachments.samples.count != 1)
        throw std::invalid_argument("DecalPass: Exactly one single-sample color attachment is required.");

    m_device = &context.device;

    BindingLayoutDesc layout;
    layout.debugName = "Decal layout";
    layout.allowVertexInput = false;
    layout.constantBuffers = {{0, 0, ShaderVisibility::Pixel}};
    layout.resources = {{BindingType::SampledResource, 0, 2}};
    layout.samplers = {{0, 0, ShaderVisibility::Pixel, SamplerFilter::Linear,
                        AddressMode::Clamp, AddressMode::Clamp, AddressMode::Clamp}};
    m_layout = m_device->createBindingLayout(layout);

    constexpr auto shaderPath = "assets/shaders/post/decal.hlsl";
    auto vs = m_device->createShader({shaderPath, "VSMain", ShaderStage::Vertex});
    auto ps = m_device->createShader({shaderPath, "PSMain", ShaderStage::Pixel});
    auto pipeline = GraphicsPipelineDesc::fullscreen();
    pipeline.debugName = "Decal pass";
    pipeline.vertexShader = vs.get();
    pipeline.pixelShader = ps.get();
    pipeline.bindingLayout = m_layout.get();
    pipeline.attachments = context.attachments;
    pipeline.attachments.depthFormat = Format::Unknown;
    pipeline.blend[0] = BlendDesc::alpha();
    // 只混合場景 RGB，保留場景 Alpha。
    pipeline.blend[0].writeMask = 0x07;
    m_pipeline = m_device->createGraphicsPipeline(pipeline);

    for (auto& frame : m_frames)
        frame = {};
}

void DecalPass::setProjector(const Matrix& worldToClip) noexcept
{
    m_worldToClip = worldToClip;
}

void DecalPass::addPasses(RenderGraph& graph, const RenderFrameResources& frame)
{
    if (!m_decal)
        throw std::logic_error("DecalPass: Use addSceneDecals() for scene decals.");
    addDraws(graph, frame, {{m_decal, m_worldToClip}}, std::nullopt);
}

void DecalPass::addSceneDecals(RenderGraph& graph, const RenderFrameResources& frame, const Scene& scene,
                               std::optional<RHI::Viewport> viewport)
{
    if (!scene.HasDecals())
        return;

    std::vector<Draw> draws;
    const Frustum frustum = Frustum::FromViewProjection(frame.view.view * frame.view.projection);
    scene.ForEachVisibleDecal(frustum, [&](const DecalSettings& decal, const Matrix& world) {
        const float determinant = DirectX::XMVectorGetX(DirectX::XMMatrixDeterminant(world));
        if (!std::isfinite(determinant) || determinant == 0.0f)
            return;

        Matrix inverseWorld;
        inverseWorld.Inverse(world);
        Matrix projection = Matrix::Identity;
        projection._11 = 2.0f / decal.size.x;
        projection._22 = 2.0f / decal.size.y;
        projection._33 = 1.0f / decal.size.z;
        projection._43 = 0.5f;
        draws.push_back({decal.texture, inverseWorld * projection});
    });

    if (!draws.empty())
        addDraws(graph, frame, std::move(draws), viewport);
}

void DecalPass::addDraws(RenderGraph& graph, const RenderFrameResources& frame, std::vector<Draw> draws,
                         std::optional<RHI::Viewport> viewport)
{
    struct PassData
    {
        RenderGraphTexture depth;
        DecalConstants constants{};
        std::vector<Draw> draws;
    };

    const auto view = viewport.value_or(RHI::Viewport{0.0f, 0.0f, static_cast<float>(frame.view.width),
                                                     static_cast<float>(frame.view.height)});
    graph.addPass<PassData>(
        "Project decal",
        [&](RenderGraphBuilder& builder, PassData& data) {
            data.depth = frame.sceneDepth;
            data.constants.inverseViewProjection.Inverse(frame.view.view * frame.view.projection);
            data.constants.inverseWidth = 1.0f / view.width;
            data.constants.inverseHeight = 1.0f / view.height;
            data.constants.viewportX = view.x;
            data.constants.viewportY = view.y;
            data.draws = std::move(draws);
            builder.read(frame.sceneDepth);
            builder.setColorTarget(frame.sceneColor);
        },
        [this, viewport](const PassData& data, RenderGraphContext& context) {
            using namespace RHI;
            auto& bindings = m_frames.at(context.frameIndex);
            auto depth = m_device->createTextureView(context.texture(data.depth));
            if (data.draws.size() > bindings.constantViews.size())
            {
                FrameBindings expanded;
                expanded.constantViews.reserve(data.draws.size());
                expanded.constants = m_device->createBuffer(
                    {constantStride * data.draws.size(), BufferUsage::Constant, MemoryType::Upload,
                     ResourceState::GenericRead});
                for (std::size_t index = 0; index < data.draws.size(); ++index)
                    expanded.constantViews.push_back(m_device->createBufferView(expanded.constants,
                        {BindingType::ConstantBuffer, index * constantStride, sizeof(DecalConstants)}));
                bindings = std::move(expanded);
            }

            if (viewport)
            {
                const auto& rect = *viewport;
                context.commands.setViewport(rect, {static_cast<std::int32_t>(rect.x), static_cast<std::int32_t>(rect.y),
                    static_cast<std::int32_t>(rect.x + rect.width), static_cast<std::int32_t>(rect.y + rect.height)});
            }

            context.commands.setPipeline(*m_pipeline);
            DecalConstants constants = data.constants;
            for (std::size_t index = 0; index < data.draws.size(); ++index)
            {
                const auto& draw = data.draws[index];
                constants.worldToDecalClip = draw.worldToClip;
                bindings.constants->write(index * constantStride, std::as_bytes(std::span{&constants, 1}));
                context.commands.transition(*draw.texture, ResourceState::ShaderRead);
                BindingSetDesc desc;
                desc.layout = m_layout.get();
                desc.debugName = "Decal bindings";
                desc.buffers = {{0, 0, bindings.constantViews[index]}};
                desc.textures = {{0, 0, depth}, {1, 0, m_device->createTextureView(draw.texture)}};
                auto set = m_device->createBindingSet(desc);
                context.commands.setBindingSet(*set);
                context.commands.draw(3);
            }
        });
}
}
