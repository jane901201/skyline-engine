#include <catch2/catch_test_macros.hpp>
#include "gpu_test_utils.h"

#include "graphics_engine.h"
#include "render_pass/imgui_overlay_pass.h"
#include "render_pass/renderer.h"
#include "render_pass/scene_renderer.h"
#include "render_pass/render_view.h"
#include "root_signature.h"
#include "scene/decal.h"
#include "shader.h"
#include "ui/imgui_system.h"

#include <directx/d3d12sdklayers.h>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <vector>

TEST_CASE("RHI pipeline adapters render the sky cloud path across resize", "[gpu][rhi]")
{
    // 使用隱藏視窗驗證實際引擎路徑，不開啟互動式範例視窗。
    std::unique_ptr<std::remove_pointer_t<HWND>, decltype(&DestroyWindow)> window(
        CreateWindowExW(0, L"STATIC", L"RHI integration test", WS_OVERLAPPEDWINDOW,
                        0, 0, 64, 64, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr), &DestroyWindow);
    REQUIRE(window != nullptr);

    Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    REQUIRE(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))));
    debug->EnableDebugLayer();

    GraphicsEngine engine;
    REQUIRE_THROWS_AS(engine.getRhiDevice(), std::logic_error);
    REQUIRE_THROWS_AS(engine.getBackBufferLayout(), std::logic_error);
    REQUIRE(engine.init(window.get(), 64, 64, RenderTest::adapterPreference()));
    RenderTest::checkAdapter(*engine.getD3DDevice());
    const auto initialLayout = engine.getBackBufferLayout();
    REQUIRE(initialLayout.colorCount == 1);
    REQUIRE(initialLayout.colorFormats[0] == Skyline::RHI::Format::Rgba8Unorm);
    REQUIRE(initialLayout.depthFormat == Skyline::RHI::Format::D32Float);
    REQUIRE(initialLayout.samples.count == 1);

    Microsoft::WRL::ComPtr<ID3D12InfoQueue> messages;
    REQUIRE(SUCCEEDED(engine.getD3DDevice()->QueryInterface(IID_PPV_ARGS(&messages))));

    RootSignature layout;
    REQUIRE(layout.init(D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_WRAP,
                         D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_TEXTURE_ADDRESS_MODE_WRAP));
    Shader vs, ps, missing;
    vs.loadVS(RHI_TEST_SHADER_PATH, "VSMain");
    ps.loadPS(RHI_TEST_SHADER_PATH, "PSMain");
    PipelineState pipeline;
    auto desc = Skyline::RHI::GraphicsPipelineDesc::fullscreen();
    desc.attachments = initialLayout;
    desc.vertexInput = {{"POSITION", 0, Skyline::RHI::Format::Rgb32Float}};
    REQUIRE_THROWS_AS(pipeline.init(desc, engine, layout, missing, ps), std::invalid_argument);
    REQUIRE_THROWS_AS(pipeline.init(desc, engine, layout, ps, vs), std::invalid_argument);
    REQUIRE_NOTHROW(pipeline.init(desc, engine, layout, vs, ps));
    const auto* original = pipeline.get();
    REQUIRE_THROWS_AS(pipeline.init(desc, engine, layout, ps, vs), std::invalid_argument);
    REQUIRE(pipeline.get() == original);

    auto& device = engine.getRhiDevice();
    auto rhiLayout = device.createBindingLayout({});
    auto rhiVs = device.createShader({RHI_TEST_SHADER_PATH, "VSMain", Skyline::RHI::ShaderStage::Vertex});
    auto rhiPs = device.createShader({RHI_TEST_SHADER_PATH, "PSMain", Skyline::RHI::ShaderStage::Pixel});
    auto rhiDesc = Skyline::RHI::GraphicsPipelineDesc::fullscreen();
    rhiDesc.vertexInput = {{"POSITION", 0, Skyline::RHI::Format::Rgb32Float}};
    rhiDesc.vertexShader = rhiVs.get();
    rhiDesc.pixelShader = rhiPs.get();
    rhiDesc.bindingLayout = rhiLayout.get();
    rhiDesc.attachments = initialLayout;
    auto ownedPipeline = device.createGraphicsPipeline(rhiDesc);
    // 驗證一般範例使用的中立管線命令轉接，隨後由 Renderer 設定場景管線。
    engine.beginRender();
    REQUIRE_THROWS_AS(engine.getRenderContext().setComputePipeline(*ownedPipeline), std::invalid_argument);
    engine.getRenderContext().setGraphicsPipeline(*ownedPipeline);
    engine.endRender();

    Renderer renderer(engine);
    renderer.setToneMapSettings({ToneMapOperator::Reinhard, 1.5f, true, 2.2f});
    auto settings = renderer.getCloudSettings();
    settings.cloudCount = 64;
    settings.rayMarchSteps = 8;
    settings.lightMarchSteps = 2;
    renderer.setCloudSettings(settings);
    renderer.enableParticles({.count = 65});
    REQUIRE_NOTHROW(renderer.init());
    REQUIRE_THROWS_AS(renderer.enableParticles(), std::logic_error);
    Skyline::UI::ImGuiSystem ui;
    REQUIRE_THROWS_AS(Skyline::ImGuiOverlayPass{ui}, std::logic_error);
    REQUIRE_NOTHROW(ui.initialize(window.get(), engine));
    const Skyline::ImGuiOverlayPass overlay(ui);
    renderer.setImGuiOverlay(&overlay);
    const auto buildUi = [&ui] {
        ui.beginFrame();
        ui.beginWindow("RHI integration");
        float color[3]{1, 0, 0};
        ui.colorSliders("Color", color);
        ui.endWindow();
    };
    for (int frame = 0; frame < 3; ++frame)
    {
        buildUi();
        engine.beginRender();
        renderer.render();
        engine.endRender();
    }
    renderer.setImGuiOverlay(nullptr);

    // 環境與不透明場景共用相機；初始化後更新色調設定，並在縮放後繼續使用相同階段。
    Skyline::Scene scene;
    Skyline::Camera camera;
    camera.SetViewport(64, 64);
    Skyline::SceneRenderer sceneRenderer(2);
    sceneRenderer.init({device, Renderer::sceneAttachmentLayout(), 64, 64}, true);
    const auto cube = scene.CreateEntity("Integration cube");
    Skyline::Transform transform;
    transform.position = Vector3(0, 0, 4);
    scene.SetLocalTransform(cube, transform);
    Skyline::Renderable renderable;
    renderable.mesh = sceneRenderer.CubeMesh();
    renderable.localBounds = AABB(Vector3(-0.5f, -0.5f, -0.5f), Vector3(0.5f, 0.5f, 0.5f));
    scene.SetRenderable(cube, renderable);
    auto decalTexture = device.createTexture({1, 1});
    auto upload = device.createCommandContext();
    constexpr std::array<std::uint8_t, 4> decalPixel{32, 220, 32, 255};
    upload->begin();
    upload->uploadTexture(*decalTexture, std::as_bytes(std::span{decalPixel}), 4);
    upload->submitAndWait();
    Skyline::Decal decal(scene, {decalTexture, Vector3(1.0f, 1.0f, 0.25f)}, "Cube decal", cube);
    decal.SetLocalTransform(Skyline::Transform(Vector3(0, 0, -0.5f)));
    sceneRenderer.SetScene(&scene);
    sceneRenderer.SetCamera(&camera);
    renderer.setSceneRenderer(&sceneRenderer);
    renderer.setCamera(&camera, Skyline::environmentFromYUpWorld());
    renderer.setToneMapSettings({ToneMapOperator::Exponential, 0.75f, true, 2.4f});
    auto invalidToneMap = renderer.getToneMapSettings();
    invalidToneMap.exposure = 0;
    REQUIRE_THROWS_AS(renderer.setToneMapSettings(invalidToneMap), std::invalid_argument);
    REQUIRE(renderer.getToneMapSettings().exposure == 0.75f);
    for (int frame = 0; frame < 2; ++frame)
    {
        engine.beginRender();
        renderer.render();
        engine.endRender();
        REQUIRE(sceneRenderer.LastDrawCount() == 1);
    }
    engine.resize(96, 64);
    camera.SetViewport(96, 64);
    const auto resizedLayout = engine.getBackBufferLayout();
    REQUIRE(resizedLayout.colorFormats == initialLayout.colorFormats);
    REQUIRE(resizedLayout.depthFormat == initialLayout.depthFormat);
    renderer.setImGuiOverlay(&overlay);
    buildUi();
    engine.beginRender();
    renderer.render();
    engine.endRender();
    REQUIRE(sceneRenderer.LastDrawCount() == 1);
    renderer.setImGuiOverlay(nullptr);
    renderer.setSceneRenderer(nullptr);
    renderer.setCamera(nullptr, Matrix::Identity);

    Renderer deferredRenderer(engine);
    deferredRenderer.setCloudSettings(renderer.getCloudSettings());
    deferredRenderer.enableParticles({.count = 65});
    REQUIRE_THROWS_AS(deferredRenderer.init(Skyline::RenderingPath::Deferred), std::logic_error);
    deferredRenderer.setSceneRenderer(&sceneRenderer);
    deferredRenderer.setCamera(&camera, Skyline::environmentFromYUpWorld());
    REQUIRE_NOTHROW(deferredRenderer.init(Skyline::RenderingPath::Deferred));
    REQUIRE_THROWS_AS(deferredRenderer.setSceneRenderer(nullptr), std::invalid_argument);
    deferredRenderer.setImGuiOverlay(&overlay);
    buildUi();
    engine.beginRender();
    deferredRenderer.render();
    engine.endRender();
    REQUIRE(sceneRenderer.LastDrawCount() == 1);
    deferredRenderer.setImGuiOverlay(nullptr);
    ui.shutdown();

    // 已完成提交與等待後，檢查初始化及影格命令是否產生原生錯誤。
    for (UINT64 index = 0; index < messages->GetNumStoredMessagesAllowedByRetrievalFilter(); ++index)
    {
        SIZE_T size = 0;
        REQUIRE(SUCCEEDED(messages->GetMessage(index, nullptr, &size)));
        std::vector<std::byte> storage(size);
        auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        REQUIRE(SUCCEEDED(messages->GetMessage(index, message, &size)));
        INFO(message->pDescription);
        REQUIRE(message->Severity != D3D12_MESSAGE_SEVERITY_ERROR);
        REQUIRE(message->Severity != D3D12_MESSAGE_SEVERITY_CORRUPTION);
    }
}
