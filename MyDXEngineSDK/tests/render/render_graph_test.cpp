#include <catch2/catch_test_macros.hpp>
#include "gpu_test_utils.h"

#include <directx/d3d12sdklayers.h>
#include <wrl/client.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "backends/d3d12/d3d12_device.h"
#include "render_graph/render_graph.h"
#include "render_pass/common_pass.h"
#include "render_pass/decal_pass.h"
#include "render_pass/light_pass.h"
#include "render_pass/particle_pass.h"
#include "render_pass/tone_map_pass.h"
#include "render_pass/deferred_lighting_pass.h"
#include "render_pass/render_view.h"
#include "render_pass/scene_renderer.h"
#include "scene/decal.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
using namespace Skyline;
using namespace Skyline::RHI;

struct GraphFixture
{
    Microsoft::WRL::ComPtr<ID3D12Device> native;
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;
    std::unique_ptr<Device> device;

    GraphFixture()
    {
        Microsoft::WRL::ComPtr<ID3D12Debug> debug;
        REQUIRE(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))));
        debug->EnableDebugLayer();
        native = RenderTest::createNativeDevice();
        REQUIRE(SUCCEEDED(native.As(&messages)));
        device = Skyline::D3D12::createDevice(*native.Get());
    }

    // 狀態轉換錯誤會以 D3D12 Debug Layer 的 Error 訊息出現
    void checkMessages()
    {
        for (UINT64 index = 0; index < messages->GetNumStoredMessagesAllowedByRetrievalFilter(); ++index)
        {
            SIZE_T size = 0;
            REQUIRE(SUCCEEDED(messages->GetMessage(index, nullptr, &size)));
            auto storage = std::make_unique<std::byte[]>(size);
            auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.get());
            REQUIRE(SUCCEEDED(messages->GetMessage(index, message, &size)));
            INFO(message->pDescription);
            REQUIRE(message->Severity != D3D12_MESSAGE_SEVERITY_ERROR);
            REQUIRE(message->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION);
        }
    }
};

struct Empty
{
};

RenderGraphTextureDesc colorDesc(std::uint32_t size = 8)
{
    return {"Color", size, size, Format::Rgba8Unorm, TextureUsage::RenderTarget | TextureUsage::Sampled};
}

RenderGraphTextureDesc depthDesc(std::uint32_t size = 8)
{
    return {"Depth", size, size, Format::D32Float, TextureUsage::DepthStencil | TextureUsage::Sampled};
}
} // namespace

TEST_CASE("GPU particles render across frame slots and respect scene depth", "[gpu][render-graph][particles]")
{
    GraphFixture fixture;
    auto& device = *fixture.device;
    constexpr std::uint32_t size = 64;
    auto attachments = sceneAttachmentLayout();
    attachments.colorFormats[0] = Format::Rgba8Unorm;
    ParticlePass particles({.count = 65, .boundarySize = 0.25f, .speed = 0.0f, .size = 0.3f});
    particles.init({device, attachments, size, size});

    RenderGraphTexturePool pool(device);
    auto commands = device.createCommandContext();
    auto output = device.createTexture({size, size, Format::Rgba8Unorm,
        TextureUsage::RenderTarget | TextureUsage::CopySource, ResourceState::RenderTarget});
    const auto render = [&](std::uint32_t frameIndex, float depth) {
        RenderGraph graph(pool);
        RenderFrameResources frame;
        frame.view.view.MakeLookAt({0.0f, 0.0f, -3.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
        frame.view.projection.MakeProjectionMatrix(Math::PI / 4.0f, 1.0f, 0.1f, 10.0f);
        frame.view.width = size;
        frame.view.height = size;
        frame.sceneColor = graph.importTexture(output);
        frame.sceneDepth = graph.createTexture(depthDesc(size));
        graph.addPass<Empty>("Clear", [&](RenderGraphBuilder& builder, Empty&) {
            builder.setColorTarget(frame.sceneColor, std::array<float, 4>{});
            builder.setDepthTarget(frame.sceneDepth, RenderGraphDepthAccess::Write, depth);
        }, [](const Empty&, RenderGraphContext&) {});
        particles.addPasses(graph, frame);
        commands->begin();
        graph.execute(*commands, frameIndex);
        return commands->readTexture(*output);
    };

    const auto lit = [](std::byte value) { return value != std::byte{0}; };
    const auto first = render(0, 1.0f);
    REQUIRE(std::any_of(first.begin(), first.end(), lit));
    CHECK(particles.dispatchGroupCount() == 2);
    CHECK(render(1, 1.0f) == first);
    const auto occluded = render(0, 0.0f);
    CHECK(std::none_of(occluded.begin(), occluded.end(), lit));
    fixture.checkMessages();
}

TEST_CASE("Scene decal nodes project independently and skip empty views", "[gpu][render-graph][decal]")
{
    GraphFixture fixture;
    auto& device = *fixture.device;
    auto commands = device.createCommandContext();
    const auto makeTexture = [&](std::array<std::uint8_t, 4> pixel) {
        auto texture = device.createTexture({1, 1});
        commands->begin();
        commands->uploadTexture(*texture, std::as_bytes(std::span{pixel}), 4, ResourceState::CopyDestination);
        commands->submitAndWait();
        return texture;
    };
    const auto red = makeTexture({255, 0, 0, 255});
    const auto green = makeTexture({0, 255, 0, 255});

    Scene scene;
    Node parent(scene, "Parent");
    const auto originalCount = scene.EntityCount();
    REQUIRE_THROWS_AS((Decal{scene, {}}), std::invalid_argument);
    CHECK(scene.EntityCount() == originalCount);
    Decal left(scene, {red, Vector3(0.7f, 0.7f, 0.4f)}, "Left", parent.Id());
    Decal right(scene, {green, Vector3(0.7f, 0.7f, 0.4f)}, "Right");
    parent.SetLocalTransform(Transform(Vector3(-0.5f, 0, 0)));
    left.SetLocalTransform(Transform(Vector3(0, 0, 0.5f)));
    right.SetLocalTransform(Transform(Vector3(0.5f, 0, 0.5f)));
    CHECK(left.Parent() == parent.Id());
    CHECK(parent.Children() == std::vector<EntityId>{left.Id()});

    constexpr std::uint32_t size = 16;
    AttachmentLayout attachments;
    attachments.colorCount = 1;
    attachments.colorFormats[0] = Format::Rgba8Unorm;
    DecalPass pass;
    pass.init({device, attachments, size, size});
    RenderGraphTexturePool pool(device);
    auto color = device.createTexture({size, size, Format::Rgba8Unorm,
        TextureUsage::RenderTarget | TextureUsage::CopySource, ResourceState::RenderTarget});
    const auto render = [&](bool expectDecals, std::optional<Viewport> viewport = std::nullopt) {
        RenderGraph graph(pool);
        RenderFrameResources frame;
        frame.view.view = Matrix::Identity;
        frame.view.projection = Matrix::Identity;
        frame.view.width = size;
        frame.view.height = size;
        frame.sceneColor = graph.importTexture(color);
        frame.sceneDepth = graph.createTexture(depthDesc(size));
        graph.addPass<Empty>("Receiver", [&](RenderGraphBuilder& builder, Empty&) {
            builder.setColorTarget(frame.sceneColor, std::array{0.0f, 0.0f, 0.0f, 1.0f});
            builder.setDepthTarget(frame.sceneDepth, RenderGraphDepthAccess::Write, 0.5f);
        }, [](const Empty&, RenderGraphContext&) {});
        pass.addSceneDecals(graph, frame, scene, viewport);
        CHECK(graph.passNames().size() == (expectDecals ? 2 : 1));
        commands->begin();
        graph.execute(*commands, 0);
        return commands->readTexture(*color);
    };
    const auto channel = [](const auto& pixels, std::uint32_t x, std::size_t component) {
        return std::to_integer<int>(pixels[(8 * size + x) * 4 + component]);
    };

    const auto pixels = render(true);
    CHECK(channel(pixels, 4, 0) == 255);
    CHECK(channel(pixels, 4, 1) == 0);
    CHECK(channel(pixels, 12, 0) == 0);
    CHECK(channel(pixels, 12, 1) == 255);
    const auto clipped = render(true, Viewport{4, 4, 8, 8});
    CHECK(channel(clipped, 6, 0) == 255);
    CHECK(channel(clipped, 10, 1) == 255);
    CHECK(channel(clipped, 12, 1) == 0);

    parent.SetLocalTransform(Transform(Vector3(-4, 0, 0)));
    right.SetVisible(false);
    const auto empty = render(false);
    CHECK(channel(empty, 4, 0) == 0);
    CHECK(channel(empty, 12, 1) == 0);
    scene.DestroyEntity(parent.Id());
    CHECK_FALSE(scene.IsAlive(left.Id()));
    scene.DestroyEntity(right.Id());
    CHECK_FALSE(scene.HasDecals());
    fixture.checkMessages();
}

TEST_CASE("Render graph clears transient targets and samples color and depth in a later pass", "[gpu][render-graph]")
{
    GraphFixture fixture;
    auto& device = *fixture.device;

    BindingLayoutDesc layoutDesc;
    layoutDesc.resources = {{BindingType::SampledResource, 0, 2}};
    layoutDesc.allowVertexInput = false;
    auto layout = device.createBindingLayout(layoutDesc);
    auto vs = device.createShader({RENDER_GRAPH_TEST_SHADER_PATH, "VSMain", ShaderStage::Vertex});
    auto ps = device.createShader({RENDER_GRAPH_TEST_SHADER_PATH, "PSMain", ShaderStage::Pixel});
    auto pipelineDesc = GraphicsPipelineDesc::fullscreen();
    pipelineDesc.vertexShader = vs.get();
    pipelineDesc.pixelShader = ps.get();
    pipelineDesc.bindingLayout = layout.get();
    pipelineDesc.attachments.colorCount = 1;
    pipelineDesc.attachments.colorFormats[0] = Format::Rgba8Unorm;
    auto pipeline = device.createGraphicsPipeline(pipelineDesc);

    auto output = device.createTexture(
        {8, 8, Format::Rgba8Unorm, TextureUsage::RenderTarget | TextureUsage::CopySource, ResourceState::RenderTarget});

    RenderGraphTexturePool pool(device);
    RenderGraph graph(pool);
    const RenderGraphTexture color = graph.createTexture(colorDesc());
    const RenderGraphTexture depth = graph.createTexture(depthDesc());
    const RenderGraphTexture target = graph.importTexture(output);

    graph.addPass<Empty>(
        "Clear",
        [&](RenderGraphBuilder& builder, Empty&) {
            builder.setColorTarget(color, std::array<float, 4>{1.0f, 0.0f, 0.0f, 1.0f});
            builder.setDepthTarget(depth, RenderGraphDepthAccess::Write, 0.25f);
        },
        [](const Empty&, RenderGraphContext&) {});

    struct CompositeData
    {
        RenderGraphTexture color;
        RenderGraphTexture depth;
    };
    std::unique_ptr<BindingSet> bindings;
    graph.addPass<CompositeData>(
        "Composite",
        [&](RenderGraphBuilder& builder, CompositeData& data) {
            data.color = color;
            data.depth = depth;
            builder.read(color);
            builder.read(depth);
            builder.setColorTarget(target, std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f});
        },
        [&](const CompositeData& data, RenderGraphContext& context) {
            BindingSetDesc setDesc;
            setDesc.layout = layout.get();
            setDesc.textures = {
                {0, 0, device.createTextureView(context.texture(data.color), {BindingType::SampledResource})},
                {1, 0, device.createTextureView(context.texture(data.depth), {BindingType::SampledResource})}};
            bindings = device.createBindingSet(setDesc);
            context.commands.setPipeline(*pipeline);
            context.commands.setBindingSet(*bindings);
            context.commands.draw(3);
        });

    REQUIRE(graph.passNames() == std::vector<std::string>{"Clear", "Composite"});

    auto commands = device.createCommandContext();
    commands->begin();
    graph.execute(*commands, 0);
    const auto pixels = commands->readTexture(*output);

    // 第一個 Pass 清成紅色、深度 0.25；第二個 Pass 以 SRV 讀回並把深度寫進 Alpha
    const std::size_t center = (4 * 8 + 4) * 4;
    REQUIRE(pixels[center + 0] == std::byte{255});
    REQUIRE(pixels[center + 1] == std::byte{0});
    REQUIRE(pixels[center + 2] == std::byte{0});
    REQUIRE(pixels[center + 3] == std::byte{64});
    REQUIRE(pool.textureCount() == 2);
    fixture.checkMessages();
}

TEST_CASE("Render graph texture pool reuses matching textures and releases unused ones", "[gpu][render-graph]")
{
    GraphFixture fixture;
    RenderGraphTexturePool pool(*fixture.device);

    const auto first = pool.acquire(colorDesc());
    const auto second = pool.acquire(colorDesc());
    REQUIRE(first != second); // 同一影格內同描述的兩張貼圖不能共用
    pool.endFrame();

    REQUIRE(pool.acquire(colorDesc()) == first);
    pool.endFrame();
    REQUIRE(pool.textureCount() == 1); // 第二張在上一影格沒被使用而釋放

    // 視窗縮放後尺寸不同，舊尺寸的貼圖在下一次 endFrame 釋放
    const auto resized = pool.acquire(colorDesc(16));
    REQUIRE(resized != first);
    pool.endFrame();
    REQUIRE(pool.textureCount() == 1);
}

TEST_CASE("Render graph rejects undefined reads and undeclared or invalid accesses", "[gpu][render-graph]")
{
    GraphFixture fixture;
    auto& device = *fixture.device;
    RenderGraphTexturePool pool(device);
    auto commands = device.createCommandContext();

    SECTION("reading a texture before any pass writes it")
    {
        RenderGraph graph(pool);
        const auto color = graph.createTexture(colorDesc());
        const auto target = graph.createTexture(colorDesc());
        graph.addPass<Empty>(
            "Reader",
            [&](RenderGraphBuilder& builder, Empty&) {
                builder.read(color);
                builder.setColorTarget(target, std::array<float, 4>{});
            },
            [](const Empty&, RenderGraphContext&) {});
        commands->begin();
        REQUIRE_THROWS_AS(graph.execute(*commands, 0), std::logic_error);
    }

    SECTION("loading a color target that has no contents yet")
    {
        RenderGraph graph(pool);
        const auto target = graph.createTexture(colorDesc());
        graph.addPass<Empty>(
            "Loader", [&](RenderGraphBuilder& builder, Empty&) { builder.setColorTarget(target); },
            [](const Empty&, RenderGraphContext&) {});
        commands->begin();
        REQUIRE_THROWS_AS(graph.execute(*commands, 0), std::logic_error);
    }

    SECTION("using a texture that the pass did not declare")
    {
        RenderGraph graph(pool);
        const auto declared = graph.createTexture(colorDesc());
        const auto undeclared = graph.createTexture(colorDesc());
        graph.addPass<Empty>(
            "Writer",
            [&](RenderGraphBuilder& builder, Empty&) {
                builder.setColorTarget(declared, std::array<float, 4>{});
            },
            [&](const Empty&, RenderGraphContext& context) { (void)context.texture(undeclared); });
        commands->begin();
        REQUIRE_THROWS_AS(graph.execute(*commands, 0), std::logic_error);
    }

    SECTION("invalid declarations fail during setup")
    {
        RenderGraph graph(pool);
        const auto color = graph.createTexture(colorDesc());
        const auto depth = graph.createTexture(depthDesc());
        const auto backBuffer = graph.importBackBuffer(8, 8);
        REQUIRE_THROWS_AS(graph.addPass<Empty>(
                              "Back buffer read", [&](RenderGraphBuilder& builder, Empty&) { builder.read(backBuffer); },
                              [](const Empty&, RenderGraphContext&) {}),
                          std::invalid_argument);
        REQUIRE_THROWS_AS(graph.addPass<Empty>(
                              "Read-only clear",
                              [&](RenderGraphBuilder& builder, Empty&) {
                                  builder.setDepthTarget(depth, RenderGraphDepthAccess::ReadOnly, 1.0f);
                              },
                              [](const Empty&, RenderGraphContext&) {}),
                          std::invalid_argument);
        REQUIRE_THROWS_AS(graph.addPass<Empty>(
                              "Color as depth",
                              [&](RenderGraphBuilder& builder, Empty&) {
                                  builder.setDepthTarget(color, RenderGraphDepthAccess::Write, 1.0f);
                              },
                              [](const Empty&, RenderGraphContext&) {}),
                          std::invalid_argument);
    }
}

TEST_CASE("Render graph validates attachment hazards before executing callbacks or allocating textures", "[gpu][render-graph]")
{
    GraphFixture fixture;
    RenderGraphTexturePool pool(*fixture.device);
    RenderGraph graph(pool);
    auto commands = fixture.device->createCommandContext();
    const auto color = graph.createTexture(colorDesc());
    const auto depth = graph.createTexture(depthDesc());
    bool called = false;

    graph.addPass<Empty>("Earlier pass", [](RenderGraphBuilder&, Empty&) {},
        [&](const Empty&, RenderGraphContext&) { called = true; });
    graph.addPass<Empty>("Invalid pass", [&](RenderGraphBuilder& builder, Empty&) {
        SECTION("read and render the same texture")
        {
            builder.read(color);
            builder.setColorTarget(color, std::array<float, 4>{});
        }
        SECTION("depth target without a color target")
        {
            builder.setDepthTarget(depth, RenderGraphDepthAccess::Write, 1.0f);
        }
        SECTION("different color and depth dimensions")
        {
            const auto largeDepth = builder.createTexture(depthDesc(16));
            builder.setColorTarget(color, std::array<float, 4>{});
            builder.setDepthTarget(largeDepth, RenderGraphDepthAccess::Write, 1.0f);
        }
        SECTION("loading undefined depth")
        {
            builder.setColorTarget(color, std::array<float, 4>{});
            builder.setDepthTarget(depth, RenderGraphDepthAccess::ReadOnly);
        }
        SECTION("clearing the already cleared back buffer")
        {
            builder.setColorTarget(graph.importBackBuffer(8, 8), std::array<float, 4>{});
        }
        SECTION("back buffer with an unrelated depth attachment")
        {
            builder.setColorTarget(graph.importBackBuffer(8, 8));
            builder.setDepthTarget(depth, RenderGraphDepthAccess::Write, 1.0f);
        }
        SECTION("color attachment missing render target usage")
        {
            auto desc = colorDesc();
            desc.usage = TextureUsage::Sampled;
            builder.setColorTarget(builder.createTexture(desc), std::array<float, 4>{});
        }
    }, [](const Empty&, RenderGraphContext&) {});

    commands->begin();
    REQUIRE_THROWS_AS(graph.execute(*commands, 0), std::logic_error);
    CHECK_FALSE(called);
    CHECK(pool.textureCount() == 0);
}

TEST_CASE("Render graph validates resource descriptions handles and declarations", "[gpu][render-graph]")
{
    GraphFixture fixture;
    RenderGraphTexturePool pool(*fixture.device);
    RenderGraph graph(pool);
    const auto color = graph.createTexture(colorDesc());
    SECTION("zero dimensions and null imports")
    {
        CHECK_THROWS_AS(graph.createTexture(colorDesc(0)), std::invalid_argument);
        CHECK_THROWS_AS(graph.importTexture(nullptr), std::invalid_argument);
        CHECK_THROWS_AS(graph.importBackBuffer(0, 8), std::invalid_argument);
        CHECK_THROWS_AS(graph.importBackBuffer(8, 0), std::invalid_argument);
        CHECK_THROWS_AS(graph.description({}), std::out_of_range);
        CHECK_THROWS_AS(graph.description({100}), std::out_of_range);
    }
    SECTION("duplicate read declarations")
    {
        REQUIRE_THROWS_AS(graph.addPass<Empty>("Duplicate", [&](RenderGraphBuilder& b, Empty&) {
            b.read(color);
            b.read(color);
        }, [](const Empty&, RenderGraphContext&) {}), std::logic_error);
    }
    SECTION("storage access without storage usage")
    {
        REQUIRE_THROWS_AS(graph.addPass<Empty>("Storage", [&](RenderGraphBuilder& b, Empty&) {
            b.readWrite(color);
        }, [](const Empty&, RenderGraphContext&) {}), std::invalid_argument);
    }
    SECTION("two color attachments")
    {
        REQUIRE_THROWS_AS(graph.addPass<Empty>("Duplicate target", [&](RenderGraphBuilder& b, Empty&) {
            b.setColorTarget(color);
            b.setColorTarget(color);
        }, [](const Empty&, RenderGraphContext&) {}), std::logic_error);
    }
}

TEST_CASE("Render graph runs callbacks in order propagates frame index and allocates only used textures", "[gpu][render-graph]")
{
    GraphFixture fixture;
    RenderGraphTexturePool pool(*fixture.device);
    RenderGraph graph(pool);
    (void)graph.createTexture(colorDesc(32));
    const auto color = graph.createTexture(colorDesc());
    std::vector<int> order;
    std::shared_ptr<Texture> written;
    graph.addPass<Empty>("Write", [&](RenderGraphBuilder& b, Empty&) {
        b.setColorTarget(color, std::array<float, 4>{0, 1, 0, 1});
    }, [&](const Empty&, RenderGraphContext& context) {
        CHECK(context.frameIndex == 1);
        written = context.texture(color);
        order.push_back(1);
    });
    graph.addPass<Empty>("Read", [&](RenderGraphBuilder& b, Empty&) { b.read(color); },
        [&](const Empty&, RenderGraphContext& context) {
            CHECK(context.texture(color) == written);
            order.push_back(2);
        });
    auto commands = fixture.device->createCommandContext();
    commands->begin();
    graph.execute(*commands, 1);
    commands->submitAndWait();
    CHECK(order == std::vector<int>{1, 2});
    CHECK(pool.textureCount() == 1);
    CHECK_THROWS_AS(graph.execute(*commands, 1), std::logic_error);
    CHECK_THROWS_AS(graph.addPass<Empty>("Late", [](RenderGraphBuilder&, Empty&) {},
        [](const Empty&, RenderGraphContext&) {}), std::logic_error);
    fixture.checkMessages();
}

TEST_CASE("Render graph pool distinguishes format and usage and releases ownership when idle", "[gpu][render-graph]")
{
    GraphFixture fixture;
    RenderGraphTexturePool pool(*fixture.device);
    auto desc = colorDesc();
    std::weak_ptr<Texture> original;
    {
        auto first = pool.acquire(desc);
        original = first;
        pool.endFrame();
        desc.name = "Renamed";
        REQUIRE(pool.acquire(desc) == first);
        pool.endFrame();
        desc.format = Format::Rgba16Float;
        auto differentFormat = pool.acquire(desc);
        CHECK(differentFormat != first);
        desc.usage = TextureUsage::Sampled;
        CHECK(pool.acquire(desc) != differentFormat);
        CHECK(pool.textureCount() == 3);
        pool.endFrame();
        CHECK(pool.textureCount() == 2);
    }
    CHECK(original.expired());
    pool.endFrame();
    CHECK(pool.textureCount() == 0);
    fixture.checkMessages();
}

TEST_CASE("Tone map pass renders HDR reference colors across operators frame slots and resize", "[gpu][tone-map]")
{
    GraphFixture fixture;
    auto& device = *fixture.device;
    AttachmentLayout attachments;
    attachments.colorCount = 1;
    attachments.colorFormats[0] = Format::Rgba8Unorm;
    ToneMapPass pass({});
    pass.init({device, attachments, 8, 8});
    RenderGraphTexturePool pool(device);
    auto commands = device.createCommandContext();

    // 使用可由半精度精確表示的 HDR 值，預期值以 CPU 公式獨立計算。
    const std::array<float, 4> hdr{0.25f, 1.0f, 4.0f, 0.125f};
    for (const auto op : {ToneMapOperator::None, ToneMapOperator::Exponential, ToneMapOperator::Reinhard})
    {
        for (const bool gamma : {false, true})
        {
            const ToneMapSettings settings{op, 1.5f, gamma, 2.2f};
            pass.setSettings(settings);
            // 兩個影格索引都先建立綁定，再以相同尺寸重用，最後換尺寸強制更新 SRV。
            for (std::uint32_t iteration = 0; iteration < 6; ++iteration)
            {
                const std::uint32_t size = iteration < 4 ? 8 : 12;
                auto output = device.createTexture({size, size, Format::Rgba8Unorm,
                    TextureUsage::RenderTarget | TextureUsage::CopySource, ResourceState::RenderTarget});
                RenderGraph graph(pool);
                RenderFrameResources frame;
                frame.sceneColor = graph.createTexture({"HDR", size, size, Format::Rgba16Float,
                    TextureUsage::RenderTarget | TextureUsage::Sampled});
                frame.backBuffer = graph.importTexture(output);
                graph.addPass<Empty>("HDR input", [&](RenderGraphBuilder& b, Empty&) {
                    b.setColorTarget(frame.sceneColor, hdr);
                }, [](const Empty&, RenderGraphContext&) {});
                pass.addPasses(graph, frame);
                REQUIRE(graph.passNames() == std::vector<std::string>{"HDR input", "Tone map"});
                commands->begin();
                graph.execute(*commands, iteration % 2);
                const auto pixels = commands->readTexture(*output);
                REQUIRE(pixels.size() == size * size * 4);
                for (std::size_t channel = 0; channel < 4; ++channel)
                {
                    float expected = 1.0f;
                    if (channel < 3)
                    {
                        expected = hdr[channel];
                        if (op == ToneMapOperator::Exponential)
                            expected = 1.0f - std::exp(-expected * settings.exposure);
                        else if (op == ToneMapOperator::Reinhard)
                            expected = expected * settings.exposure / (1.0f + expected * settings.exposure);
                        if (gamma)
                            expected = std::pow(std::clamp(expected, 0.0f, 1.0f), 1.0f / settings.gamma);
                    }
                    const int quantized = static_cast<int>(std::lround(std::clamp(expected, 0.0f, 1.0f) * 255));
                    for (std::size_t pixel = 0; pixel < size * size; ++pixel)
                    {
                        INFO("operator=" << static_cast<int>(op) << " gamma=" << gamma <<
                            " iteration=" << iteration << " channel=" << channel << " pixel=" << pixel);
                        CHECK(std::abs(std::to_integer<int>(pixels[pixel * 4 + channel]) - quantized) <= 1);
                    }
                }
            }
        }
    }
    fixture.checkMessages();
}

TEST_CASE("Scene graph outputs linear lighting while direct rendering preserves legacy tone mapping", "[gpu][render-graph][scene-renderer]")
{
    GraphFixture fixture;
    auto& device = *fixture.device;
    AttachmentLayout attachments;
    attachments.colorCount = 1;
    attachments.colorFormats[0] = Format::Rgba32Float;
    attachments.depthFormat = Format::D32Float;
    SceneRenderer renderer(2);
    renderer.init({device, attachments, 16, 16});
    Scene scene;
    Camera camera;
    camera.SetViewport(16, 16);
    camera.transform.position = Vector3(3, 1, 2);
    const auto entity = scene.CreateEntity("Visible cube");
    Transform transform;
    transform.position = Vector3(3, 1, 5);
    scene.SetLocalTransform(entity, transform);
    Renderable renderable;
    renderable.mesh = renderer.CubeMesh();
    renderable.material = renderer.AddMaterial({Vector3(0.8f, 0.4f, 0.2f), 0, 0.5f});
    renderable.localBounds = AABB(Vector3(-0.5f, -0.5f, -0.5f), Vector3(0.5f, 0.5f, 0.5f));
    scene.SetRenderable(entity, renderable);
    const auto hidden = scene.CreateEntity("Hidden cube");
    renderable.visible = false;
    scene.SetRenderable(hidden, renderable);
    renderer.SetScene(&scene);
    renderer.SetCamera(&camera);
    SceneLighting lighting;
    lighting.intensity = 0;
    renderer.SetLighting(lighting);

    auto color = device.createTexture({16, 16, Format::Rgba32Float,
        TextureUsage::RenderTarget | TextureUsage::CopySource, ResourceState::RenderTarget});
    auto depth = device.createTexture({16, 16, Format::D32Float,
        TextureUsage::DepthStencil, ResourceState::DepthWrite});
    RenderGraphTexturePool pool(device);
    RenderGraph graph(pool);
    RenderFrameResources frame;
    frame.sceneColor = graph.importTexture(color);
    frame.sceneDepth = graph.importTexture(depth);
    graph.addPass<Empty>("Clear", [&](RenderGraphBuilder& b, Empty&) {
        b.setColorTarget(frame.sceneColor, std::array<float, 4>{});
        b.setDepthTarget(frame.sceneDepth, RenderGraphDepthAccess::Write, 1.0f);
    }, [](const Empty&, RenderGraphContext&) {});
    renderer.addPasses(graph, frame);
    CHECK(graph.passNames() == std::vector<std::string>{"Clear", "Opaque"});
    auto commands = device.createCommandContext();
    commands->begin();
    graph.execute(*commands, 0);
    const auto linear = commands->readTexture(*color);
    CHECK(renderer.LastDrawCount() == 1);

    commands->begin();
    commands->setRenderTarget(*color, depth.get());
    commands->setViewport({0, 0, 16, 16}, {0, 0, 16, 16});
    commands->clearColor(*color, {0, 0, 0, 0});
    commands->clearDepth(*depth);
    renderer.execute({*commands, 1, 16, 16});
    const auto legacy = commands->readTexture(*color);
    REQUIRE(linear.size() == 16 * 16 * 4 * sizeof(float));
    REQUIRE(legacy.size() == linear.size());
    std::array<float, 4> linearCenter{}, legacyCenter{};
    const std::size_t offset = (8 * 16 + 8) * sizeof(linearCenter);
    std::memcpy(linearCenter.data(), linear.data() + offset, sizeof(linearCenter));
    std::memcpy(legacyCenter.data(), legacy.data() + offset, sizeof(legacyCenter));
    const std::array<float, 4> expected{0.02f, 0.01f, 0.005f, 1.0f};
    for (std::size_t channel = 0; channel < 4; ++channel)
    {
        INFO("channel=" << channel);
        CHECK(std::abs(linearCenter[channel] - expected[channel]) < 1e-5f);
        const float mapped = channel == 3 ? 1.0f : std::pow(expected[channel] / (1 + expected[channel]), 1.0f / 2.2f);
        CHECK(std::abs(legacyCenter[channel] - mapped) < 1e-4f);
    }
    fixture.checkMessages();
}

TEST_CASE("Deferred lighting matches forward lighting with two G-buffer attachments", "[gpu][render-graph][deferred]")
{
    GraphFixture fixture;
    auto& device = *fixture.device;
    constexpr std::uint32_t size = 64;
    auto attachments = sceneAttachmentLayout();
    attachments.colorFormats[0] = Format::Rgba32Float;
    const PassInitContext init{device, attachments, size, size};
    SceneRenderer renderer(1);
    renderer.init(init, true);
    DeferredLightingPass lightingPass;
    lightingPass.init(init);
    Scene scene;
    Camera camera;
    camera.SetViewport(size, size);
    camera.transform = Transform::LookAt({2, 1.5f, -3}, {0, 0, 0});
    renderer.SetScene(&scene);
    renderer.SetCamera(&camera);
    const SceneLighting light{{0.3f, 0.6f, -1.0f}, {1.0f, 0.8f, 0.6f}, 2.5f};
    renderer.SetLighting(light);
    Renderable surface;
    surface.mesh = renderer.CubeMesh();
    surface.material = renderer.AddMaterial({{0.7f, 0.35f, 0.2f}, 0.25f, 0.4f});
    surface.localBounds = AABB({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
    scene.SetRenderable(scene.CreateEntity("Cube"), surface);

    auto output = device.createTexture({size, size, Format::Rgba32Float,
        TextureUsage::RenderTarget | TextureUsage::CopySource, ResourceState::RenderTarget});
    RenderGraphTexturePool pool(device);
    auto commands = device.createCommandContext();
    auto render = [&](bool deferred) {
        RenderGraph graph(pool);
        RenderFrameResources frame;
        frame.view = {camera.ViewMatrix(), camera.ProjectionMatrix(), camera.transform.position, Matrix::Identity, size, size};
        frame.sceneColor = graph.importTexture(output);
        frame.sceneDepth = graph.createTexture(depthDesc(size));
        if (deferred)
            lightingPass.addPass(graph, frame, renderer.addGBufferPass(graph, frame), light);
        else
        {
            graph.addPass<Empty>("Clear", [&](RenderGraphBuilder& builder, Empty&) {
                builder.setColorTarget(frame.sceneColor, std::array<float, 4>{});
                builder.setDepthTarget(frame.sceneDepth, RenderGraphDepthAccess::Write, 1.0f);
            }, [](const Empty&, RenderGraphContext&) {});
            renderer.addPasses(graph, frame);
        }
        commands->begin();
        graph.execute(*commands, 0);
        return commands->readTexture(*output);
    };
    const auto forward = render(false);
    const auto deferred = render(true);
    REQUIRE(forward.size() == size * size * sizeof(std::array<float, 4>));
    REQUIRE(deferred.size() == forward.size());
    float maxError = 0.0f;
    std::size_t visiblePixels = 0;
    std::size_t mismatchedCoverage = 0;
    for (std::size_t offset = 0; offset < forward.size(); offset += sizeof(std::array<float, 4>))
    {
        std::array<float, 4> expected{}, actual{};
        std::memcpy(expected.data(), forward.data() + offset, sizeof(expected));
        std::memcpy(actual.data(), deferred.data() + offset, sizeof(actual));
        visiblePixels += expected[3] == 1.0f;
        mismatchedCoverage += expected[3] != actual[3];
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            REQUIRE(std::isfinite(actual[channel]));
            maxError = (std::max)(maxError, std::abs(expected[channel] - actual[channel]));
        }
    }
    CHECK(visiblePixels > 100);
    CHECK(visiblePixels < size * size);
    CHECK(mismatchedCoverage == 0);
    CHECK(maxError < 0.02f);
    fixture.checkMessages();
}

TEST_CASE("Deferred sun matches the separate HDR sun pass in a Y-up scene", "[gpu][render-graph][deferred]")
{
    GraphFixture fixture;
    auto& device = *fixture.device;
    constexpr std::uint32_t size = 65;
    auto attachments = sceneAttachmentLayout();
    attachments.colorFormats[0] = Format::Rgba32Float;
    const PassInitContext init{device, attachments, size, size};
    SceneRenderer geometry(1);
    geometry.init(init, true);
    Scene scene;
    Camera camera;
    camera.SetViewport(size, size);
    geometry.SetScene(&scene);
    geometry.SetCamera(&camera);
    const auto cube = scene.CreateEntity("Sun occluder");
    Renderable surface;
    surface.mesh = geometry.CubeMesh();
    surface.localBounds = AABB({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
    scene.SetRenderable(cube, surface);

    CloudSettings sunSettings;
    sunSettings.sunIntensity = 4.0f;
    CommonPass sky(sunSettings);
    sky.init(init);
    LightPass sun(sunSettings);
    sun.init(init);
    DeferredLightingPass deferred;
    deferred.init(init);

    const Matrix worldToEnvironment = environmentFromYUpWorld();
    auto output = device.createTexture({size, size, Format::Rgba32Float,
        TextureUsage::RenderTarget | TextureUsage::CopySource, ResourceState::RenderTarget});
    RenderGraphTexturePool pool(device);
    auto commands = device.createCommandContext();
    const auto render = [&](bool merged, bool sunEnabled = true) {
        RenderGraph graph(pool);
        RenderFrameResources frame;
        frame.view = {camera.ViewMatrix(), camera.ProjectionMatrix(), camera.transform.position,
                      worldToEnvironment, size, size};
        frame.sceneColor = graph.importTexture(output);
        frame.sceneDepth = graph.createTexture(depthDesc(size));
        graph.addPass<Empty>("Clear color", [&](RenderGraphBuilder& builder, Empty&) {
            builder.setColorTarget(frame.sceneColor, std::array<float, 4>{});
        }, [](const Empty&, RenderGraphContext&) {});
        const auto buffers = geometry.addGBufferPass(graph, frame);
        if (merged)
        {
            sky.addPasses(graph, frame);
            deferred.addPass(graph, frame, buffers, geometry.GetLighting(), sunSettings);
            CHECK(graph.passNames() == std::vector<std::string>{"Clear color", "G-buffer geometry", "Sky", "Deferred lighting"});
        }
        else
        {
            deferred.addPass(graph, frame, buffers, geometry.GetLighting());
            sky.addPasses(graph, frame);
            if (sunEnabled)
                sun.addPasses(graph, frame);
        }
        commands->begin();
        graph.execute(*commands, 0);
        return commands->readTexture(*output);
    };

    using Pixel = std::array<float, 4>;
    const auto pixelAt = [](const auto& bytes, std::size_t index) {
        Pixel pixel{};
        std::memcpy(pixel.data(), bytes.data() + index * sizeof(pixel), sizeof(pixel));
        return pixel;
    };
    const auto compare = [&](const auto& expected, const auto& actual) {
        REQUIRE(expected.size() == size * size * sizeof(Pixel));
        REQUIRE(actual.size() == expected.size());
        float maxError = 0.0f;
        bool allFinite = true;
        for (std::size_t index = 0; index < size * size; ++index)
        {
            const auto left = pixelAt(expected, index);
            const auto right = pixelAt(actual, index);
            for (std::size_t channel = 0; channel < left.size(); ++channel)
            {
                allFinite &= std::isfinite(left[channel]) && std::isfinite(right[channel]);
                maxError = (std::max)(maxError, std::abs(left[channel] - right[channel]));
            }
        }
        CHECK(allFinite);
        CHECK(maxError < 0.002f);
    };

    constexpr std::size_t center = (size / 2) * size + size / 2;
    constexpr std::array elevations{0.18f, 0.0f, -0.18f};
    constexpr std::array expectedAlpha{1.0f, 0.5f, 0.0f};
    for (std::size_t index = 0; index < elevations.size(); ++index)
    {
        INFO("elevation=" << elevations[index]);
        const Vector3 direction{0, elevations[index], 1};
        const Vector3 eye{2, 1, -3};
        camera.transform = Transform::LookAt(eye, eye + direction);
        sunSettings.sunDirection = direction;
        worldToEnvironment.Apply3x3(sunSettings.sunDirection);
        sky.setSettings(sunSettings);
        sun.setSettings(sunSettings);

        surface.visible = false;
        scene.SetRenderable(cube, surface);
        const auto separate = render(false);
        const auto merged = render(true);
        compare(separate, merged);
        CHECK(std::abs(pixelAt(merged, center)[3] - expectedAlpha[index]) < 0.002f);
        if (index == 0)
        {
            CHECK(pixelAt(merged, center)[0] > 4.0f);
            surface.visible = true;
            scene.SetRenderable(cube, surface);
            scene.SetLocalTransform(cube, Transform(eye + direction * 3.0f));
            const auto occluded = render(true);
            compare(render(false), occluded);
            CHECK(pixelAt(occluded, center) == pixelAt(render(false, false), center));
        }
    }
    fixture.checkMessages();
}
