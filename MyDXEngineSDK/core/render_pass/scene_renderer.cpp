#include "scene_renderer.h"

#include <cstddef>
#include <stdexcept>
#include <string>

#include "decal_pass.h"
#include "primitive_mesh.h"
#include "render_view.h"

namespace Skyline
{
namespace
{
// 與 assets/shaders/light.hlsl 的 cbuffer PbrConstants 一一對應（192 位元組）
struct PbrConstants
{
    DirectX::XMFLOAT4X4 world;
    DirectX::XMFLOAT4X4 worldViewProjection;
    DirectX::XMFLOAT3 camera;
    // 非 0 時 Shader 輸出線性 HDR，交給 ToneMapPass；0 時維持在 Shader 內色調映射
    float outputLinearHdr;
    DirectX::XMFLOAT3 baseColor;
    float metallic;
    DirectX::XMFLOAT3 direction;
    float roughness;
    DirectX::XMFLOAT3 lightColor;
    float lightIntensity;
};
static_assert(sizeof(PbrConstants) == 192, "PbrConstants must match the HLSL constant-buffer layout.");

constexpr const char* kShaderPath = "assets/shaders/light.hlsl";

// 調色盤的每個元素是一個 row_major float4x4，與 light.hlsl 的 SkinMatrix 對應
constexpr std::uint32_t kSkinMatrixStride = sizeof(Matrix);
static_assert(kSkinMatrixStride == 64, "Skin matrices must be tightly packed 4x4 floats.");
} // namespace

struct SceneRenderer::DrawSlot
{
    std::shared_ptr<Skyline::RHI::Buffer> buffer;
    std::unique_ptr<Skyline::RHI::BindingSet> bindings;
};

struct SceneRenderer::SkinnedGpuMesh
{
    std::shared_ptr<Skyline::RHI::Buffer> vertices;
    std::shared_ptr<Skyline::RHI::Buffer> indices;
    std::uint32_t indexCount = 0;
};

// 一份蒙皮調色盤與它專用的常數緩衝（b0 + t0 綁在同一個 BindingSet）
struct SceneRenderer::SkinSlot
{
    std::uint32_t jointCount = 0;
    std::shared_ptr<Skyline::RHI::Buffer> palette;
    std::shared_ptr<Skyline::RHI::Buffer> constants;
    std::unique_ptr<Skyline::RHI::BindingSet> bindings;
};

SceneRenderer::SceneRenderer(std::uint32_t maxObjects) : m_maxObjects(maxObjects)
{
    if (maxObjects == 0)
        throw std::invalid_argument("SceneRenderer: maxObjects must be greater than 0.");
}

SceneRenderer::~SceneRenderer() = default;

void SceneRenderer::init(const PassInitContext& context)
{
    init(context, false);
}

void SceneRenderer::init(const PassInitContext& context, bool enableDeferred)
{
    using namespace Skyline::RHI;
    m_device = &context.device;

    BindingLayoutDesc layoutDesc;
    layoutDesc.constantBuffers = {{0}};
    m_bindingLayout = context.device.createBindingLayout(layoutDesc);

    auto vertexShader = context.device.createShader({kShaderPath, "VSMain", ShaderStage::Vertex});
    auto pixelShader = context.device.createShader({kShaderPath, "PSMain", ShaderStage::Pixel});
    auto desc = GraphicsPipelineDesc::fullscreen();
    desc.debugName = "SceneRenderer";
    desc.vertexShader = vertexShader.get();
    desc.pixelShader = pixelShader.get();
    desc.bindingLayout = m_bindingLayout.get();
    desc.attachments = context.attachments;
    desc.vertexInput = {{"POSITION", 0, Format::Rgb32Float},
                        {"NORMAL", 0, Format::Rgb32Float, 0, 12},
                        {"TEXCOORD", 0, Format::Rg32Float, 0, 24}};
    desc.depth.test = true;
    desc.depth.write = true;
    m_pipeline = context.device.createGraphicsPipeline(desc);

    // 蒙皮 Pipeline：同一個 Pixel Shader，Vertex Shader 先以調色盤蒙皮；t0 是蒙皮矩陣
    BindingLayoutDesc skinnedLayoutDesc;
    skinnedLayoutDesc.debugName = "SceneRenderer skinned binding layout";
    skinnedLayoutDesc.constantBuffers = {{0}};
    skinnedLayoutDesc.resources = {{BindingType::SampledResource, 0, 1}};
    m_skinnedBindingLayout = context.device.createBindingLayout(skinnedLayoutDesc);

    auto skinnedVertexShader = context.device.createShader({kShaderPath, "VSSkinnedMain", ShaderStage::Vertex});
    auto skinnedDesc = desc;
    skinnedDesc.debugName = "SceneRenderer skinned";
    skinnedDesc.vertexShader = skinnedVertexShader.get();
    skinnedDesc.bindingLayout = m_skinnedBindingLayout.get();
    skinnedDesc.vertexInput = {{"POSITION", 0, Format::Rgb32Float},
                               {"NORMAL", 0, Format::Rgb32Float, 0, 12},
                               {"TEXCOORD", 0, Format::Rg32Float, 0, 24},
                               {"BLENDINDICES", 0, Format::Rgba32Float, 0, 32},
                               {"BLENDWEIGHT", 0, Format::Rgba32Float, 0, 48}};
    m_skinnedPipeline = context.device.createGraphicsPipeline(skinnedDesc);

    if (enableDeferred)
    {
        auto gBufferShader = context.device.createShader({kShaderPath, "PSGBuffer", ShaderStage::Pixel});
        auto gBufferLayout = desc.attachments;
        gBufferLayout.colorCount = 2;
        gBufferLayout.colorFormats[0] = Format::Rgba8Unorm;
        gBufferLayout.colorFormats[1] = Format::Rgba8Unorm;
        desc.debugName = "G-buffer geometry";
        desc.attachments = gBufferLayout;
        desc.pixelShader = gBufferShader.get();
        m_gBufferPipeline = context.device.createGraphicsPipeline(desc);
        skinnedDesc.debugName = "G-buffer skinned geometry";
        skinnedDesc.attachments = gBufferLayout;
        skinnedDesc.pixelShader = gBufferShader.get();
        m_skinnedGBufferPipeline = context.device.createGraphicsPipeline(skinnedDesc);
    }

    // 每個物件一份常數緩衝與綁定，事先建好，execute 時只寫入內容
    m_slots.resize(m_maxObjects);
    const PbrConstants empty{};
    for (DrawSlot& slot : m_slots)
    {
        slot.buffer = context.device.createBuffer(
            {sizeof(PbrConstants), BufferUsage::Constant, MemoryType::Upload, ResourceState::GenericRead});
        slot.buffer->write(0, std::as_bytes(std::span{&empty, 1}));
        auto view = context.device.createBufferView(slot.buffer, {BindingType::ConstantBuffer, 0, sizeof(PbrConstants)});
        slot.bindings = context.device.createBindingSet({m_bindingLayout.get(), {{0, 0, std::move(view)}}});
    }

    // 內建形狀與預設材質（material id 0）
    AddMaterial(SurfaceMaterial{});
    const PrimitiveGeometry cube = MakeCubeGeometry();
    const PrimitiveGeometry sphere = MakeSphereGeometry();
    const PrimitiveGeometry plane = MakePlaneGeometry();
    m_cubeMesh = AddMesh(cube.vertices, cube.indices);
    m_sphereMesh = AddMesh(sphere.vertices, sphere.indices);
    m_planeMesh = AddMesh(plane.vertices, plane.indices);
}

std::uint32_t SceneRenderer::AddMesh(std::span<const MeshVertex> vertices, std::span<const std::uint32_t> indices)
{
    if (m_device == nullptr)
        throw std::logic_error("SceneRenderer::AddMesh: call init() first.");
    auto mesh = std::make_unique<Mesh>();
    mesh->initFromGeometry(vertices, indices, *m_device);
    m_meshes.push_back(std::move(mesh));
    return static_cast<std::uint32_t>(m_meshes.size() - 1);
}

std::uint32_t SceneRenderer::AddMaterial(const SurfaceMaterial& material)
{
    m_materials.push_back(material);
    return static_cast<std::uint32_t>(m_materials.size() - 1);
}

std::uint32_t SceneRenderer::AddSkinnedMesh(std::span<const SkinnedMeshVertex> vertices,
                                            std::span<const std::uint32_t> indices)
{
    using namespace Skyline::RHI;
    if (m_device == nullptr)
        throw std::logic_error("SceneRenderer::AddSkinnedMesh: call init() first.");
    if (vertices.empty() || indices.empty() || indices.size() % 3 != 0)
        throw std::invalid_argument("SceneRenderer::AddSkinnedMesh: geometry requires vertices and a triangle list.");
    for (const std::uint32_t index : indices)
        if (index >= vertices.size())
            throw std::out_of_range("SceneRenderer::AddSkinnedMesh: index exceeds the vertex range.");

    const auto vertexBytes = std::as_bytes(vertices);
    const auto indexBytes = std::as_bytes(indices);
    SkinnedGpuMesh mesh;
    mesh.vertices = m_device->createBuffer({vertexBytes.size(), BufferUsage::Vertex | BufferUsage::CopyDestination});
    mesh.indices = m_device->createBuffer({indexBytes.size(), BufferUsage::Index | BufferUsage::CopyDestination});
    mesh.indexCount = static_cast<std::uint32_t>(indices.size());

    auto commands = m_device->createCommandContext();
    commands->begin();
    commands->uploadBuffer(*mesh.vertices, 0, vertexBytes, ResourceState::Vertex);
    commands->uploadBuffer(*mesh.indices, 0, indexBytes, ResourceState::Index);
    commands->submitAndWait();

    m_skinnedMeshes.push_back(std::move(mesh));
    return static_cast<std::uint32_t>(m_skinnedMeshes.size() - 1);
}

std::uint32_t SceneRenderer::AddSkin(std::uint32_t jointCount)
{
    using namespace Skyline::RHI;
    if (m_device == nullptr)
        throw std::logic_error("SceneRenderer::AddSkin: call init() first.");
    if (jointCount == 0)
        throw std::invalid_argument("SceneRenderer::AddSkin: jointCount must be greater than 0.");

    const std::uint64_t paletteSize = std::uint64_t(jointCount) * kSkinMatrixStride;
    SkinSlot slot;
    slot.jointCount = jointCount;
    slot.palette = m_device->createBuffer(
        {paletteSize, BufferUsage::Sampled, MemoryType::Upload, ResourceState::GenericRead, "Skin palette"});
    slot.constants = m_device->createBuffer(
        {sizeof(PbrConstants), BufferUsage::Constant, MemoryType::Upload, ResourceState::GenericRead, "Skin constants"});

    const std::vector<Matrix> identity(jointCount, Matrix::Identity);
    slot.palette->write(0, std::as_bytes(std::span{identity}));
    const PbrConstants empty{};
    slot.constants->write(0, std::as_bytes(std::span{&empty, 1}));

    auto constantView =
        m_device->createBufferView(slot.constants, {BindingType::ConstantBuffer, 0, sizeof(PbrConstants)});
    auto paletteView =
        m_device->createBufferView(slot.palette, {BindingType::SampledResource, 0, paletteSize, kSkinMatrixStride});
    slot.bindings = m_device->createBindingSet(
        {m_skinnedBindingLayout.get(), {{0, 0, std::move(constantView)}, {0, 0, std::move(paletteView)}}});

    m_skins.push_back(std::move(slot));
    return static_cast<std::uint32_t>(m_skins.size() - 1);
}

void SceneRenderer::UpdateSkin(std::uint32_t skin, std::span<const Matrix> matrices)
{
    SkinSlot& slot = m_skins.at(skin);
    if (matrices.size() != slot.jointCount)
        throw std::invalid_argument("SceneRenderer::UpdateSkin: expected " + std::to_string(slot.jointCount) +
                                    " matrices but got " + std::to_string(matrices.size()) + ".");
    // 引擎每個 Frame 結束都等 GPU 完成，所以直接覆寫同一份上傳緩衝是安全的
    slot.palette->write(0, std::as_bytes(matrices));
}

void SceneRenderer::execute(const PassFrameContext& context)
{
    recordDraws(context.commands, false, *m_pipeline, *m_skinnedPipeline);
}

void SceneRenderer::addPasses(RenderGraph& graph, const RenderFrameResources& frame)
{
    struct PassData
    {
    };

    // Renderer 已在前一個 Pass 清除場景顏色與深度，這裡只負責寫入
    graph.addPass<PassData>(
        "Opaque",
        [&frame](RenderGraphBuilder& builder, PassData&) {
            builder.setColorTarget(frame.sceneColor);
            builder.setDepthTarget(frame.sceneDepth, RenderGraphDepthAccess::Write);
        },
        [this](const PassData&, RenderGraphContext& context) {
            recordDraws(context.commands, true, *m_pipeline, *m_skinnedPipeline);
        });
}

void SceneRenderer::addDecals(RenderGraph& graph, const RenderFrameResources& frame, DecalPass& pass) const
{
    if (m_scene == nullptr || !m_scene->HasDecals())
        return;
    if (m_camera == nullptr)
        throw std::logic_error("SceneRenderer::addDecals: SetCamera must be called first.");

    RenderFrameResources decalFrame = frame;
    decalFrame.view.view = m_camera->ViewMatrix();
    decalFrame.view.projection = m_camera->ProjectionMatrix();
    std::optional<RHI::Viewport> viewport;
    if (m_viewportRect)
    {
        const auto& [x, y, width, height] = *m_viewportRect;
        viewport = RHI::Viewport{x, y, width, height};
    }
    pass.addSceneDecals(graph, decalFrame, *m_scene, viewport);
}

const Camera& SceneRenderer::GetCamera() const
{
    if (m_camera == nullptr)
        throw std::logic_error("SceneRenderer: SetCamera must be called first.");
    return *m_camera;
}

void SceneRenderer::validateDeferredSetup() const
{
    if (!m_gBufferPipeline)
        throw std::logic_error("SceneRenderer: Enable deferred rendering during initialization.");
    if (m_viewportRect)
        throw std::logic_error("SceneRenderer: The deferred path requires a full-size viewport.");
    if (m_scene == nullptr || m_camera == nullptr)
        throw std::logic_error("SceneRenderer: SetScene and SetCamera before enabling deferred rendering.");
}

GBufferResources SceneRenderer::addGBufferPass(RenderGraph& graph, const RenderFrameResources& frame)
{
    validateDeferredSetup();
    const auto width = frame.view.width;
    const auto height = frame.view.height;
    GBufferResources buffers{
        graph.createTexture({"G-buffer base color and metallic", width, height, RHI::Format::Rgba8Unorm}),
        graph.createTexture({"G-buffer normal and roughness", width, height, RHI::Format::Rgba8Unorm})};
    graph.addPass<GBufferResources>(
        "G-buffer geometry",
        [&](RenderGraphBuilder& builder, GBufferResources& data) {
            data = buffers;
            builder.addColorTarget(data.baseColorMetallic, std::array<float, 4>{});
            builder.addColorTarget(data.normalRoughness, std::array<float, 4>{});
            builder.setDepthTarget(frame.sceneDepth, RenderGraphDepthAccess::Write, 1.0f);
        },
        [this](const GBufferResources&, RenderGraphContext& context) {
            recordDraws(context.commands, true, *m_gBufferPipeline, *m_skinnedGBufferPipeline);
        });
    return buffers;
}

void SceneRenderer::recordDraws(RHI::CommandContext& commands, bool outputLinearHdr,
                                const RHI::Pipeline& pipeline, const RHI::Pipeline& skinnedPipeline)
{
    if (m_scene == nullptr || m_camera == nullptr)
        throw std::logic_error("SceneRenderer::execute: SetScene and SetCamera must be called first.");

    const Matrix viewProjection = m_camera->ViewProjectionMatrix();
    const std::vector<EntityId> visible = m_scene->QueryVisible(m_camera->GetFrustum());

    commands.setPipeline(pipeline);
    if (m_viewportRect)
    {
        const auto& [x, y, width, height] = *m_viewportRect;
        commands.setViewport(
            Skyline::RHI::Viewport{x, y, width, height, 0.0f, 1.0f},
            Skyline::RHI::Scissor{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y),
                                  static_cast<std::int32_t>(x + width), static_cast<std::int32_t>(y + height)});
    }

    // 依物件填好常數緩衝的內容（靜態與蒙皮網格共用）
    const auto makeConstants = [&](EntityId id, const Renderable& renderable) {
        if (renderable.material != invalidResource && renderable.material >= m_materials.size())
            throw std::invalid_argument("SceneRenderer::execute: entity '" + m_scene->Name(id) +
                                        "' has an invalid material id.");
        const SurfaceMaterial& material =
            m_materials[renderable.material == invalidResource ? 0 : renderable.material];

        const Matrix world = m_scene->WorldMatrix(id);
        const Matrix worldViewProjection = world * viewProjection;

        PbrConstants constants{};
        constants.world = world.mat;
        constants.worldViewProjection = worldViewProjection.mat;
        constants.camera = m_camera->transform.position.vec;
        constants.outputLinearHdr = outputLinearHdr ? 1.0f : 0.0f;
        constants.baseColor = material.baseColor.vec;
        if (id == m_highlight)
        {
            // 被強調的物件往亮黃色偏移
            constexpr DirectX::XMFLOAT3 highlight{1.0f, 0.85f, 0.2f};
            constants.baseColor.x += (highlight.x - constants.baseColor.x) * 0.65f;
            constants.baseColor.y += (highlight.y - constants.baseColor.y) * 0.65f;
            constants.baseColor.z += (highlight.z - constants.baseColor.z) * 0.65f;
        }
        constants.metallic = material.metallic;
        constants.roughness = material.roughness;
        constants.direction = m_lighting.direction.vec;
        constants.lightColor = m_lighting.color.vec;
        constants.lightIntensity = m_lighting.intensity;
        return constants;
    };

    // ----- 靜態網格 -----
    std::uint32_t drawCount = 0;
    std::vector<EntityId> skinned;
    for (const EntityId id : visible)
    {
        const Renderable& renderable = *m_scene->GetRenderable(id);
        if (renderable.skin != invalidResource)
        {
            skinned.push_back(id);
            continue;
        }
        if (renderable.mesh >= m_meshes.size())
            throw std::invalid_argument("SceneRenderer::execute: entity '" + m_scene->Name(id) +
                                        "' has no valid mesh id.");
        if (drawCount >= m_maxObjects)
            throw std::runtime_error("SceneRenderer::execute: more than " + std::to_string(m_maxObjects) +
                                     " visible objects. Increase maxObjects.");

        const PbrConstants constants = makeConstants(id, renderable);
        DrawSlot& slot = m_slots[drawCount];
        slot.buffer->write(0, std::as_bytes(std::span{&constants, 1}));
        commands.setBindingSet(*slot.bindings);
        m_meshes[renderable.mesh]->draw(commands);
        ++drawCount;
    }

    // ----- 蒙皮網格：每份 skin 有自己的常數緩衝，所以一個 Frame 只能用一次 -----
    if (!skinned.empty())
    {
        commands.setPipeline(skinnedPipeline);
        std::vector<bool> used(m_skins.size(), false);
        for (const EntityId id : skinned)
        {
            const Renderable& renderable = *m_scene->GetRenderable(id);
            if (renderable.skin >= m_skins.size())
                throw std::invalid_argument("SceneRenderer::execute: entity '" + m_scene->Name(id) +
                                            "' has an invalid skin id.");
            if (renderable.mesh >= m_skinnedMeshes.size())
                throw std::invalid_argument("SceneRenderer::execute: entity '" + m_scene->Name(id) +
                                            "' has no valid skinned mesh id.");
            if (used[renderable.skin])
                throw std::logic_error("SceneRenderer::execute: skin " + std::to_string(renderable.skin) +
                                       " is used by more than one visible entity.");
            used[renderable.skin] = true;

            const PbrConstants constants = makeConstants(id, renderable);
            SkinSlot& skin = m_skins[renderable.skin];
            skin.constants->write(0, std::as_bytes(std::span{&constants, 1}));
            commands.setBindingSet(*skin.bindings);

            const SkinnedGpuMesh& mesh = m_skinnedMeshes[renderable.mesh];
            commands.setVertexBuffer(*mesh.vertices, sizeof(SkinnedMeshVertex));
            commands.setIndexBuffer(*mesh.indices, Skyline::RHI::IndexType::Uint32);
            commands.drawIndexed(mesh.indexCount);
            ++drawCount;
        }
    }
    m_lastDrawCount = drawCount;
}
} // namespace Skyline
