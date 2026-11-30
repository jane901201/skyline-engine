#include "backends/d3d12/d3d12_interop.h"
#include "graphics_engine.h"
#include "my_engine.h"
#include "render_pass/common_pass.h"
#include "render_pass/deferred_lighting_pass.h"
#include "render_pass/light_pass.h"
#include "render_pass/render_view.h"
#include "render_pass/tone_map_pass.h"
#include "skyline_debugger.h"
#include "system.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <stdexcept>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, LPWSTR commandLine, int show)
{
    try
    {
        using namespace Skyline;
        SkylineDebugger::Initialize("DayX_Deferred");
        initWindow(instance, previous, commandLine, show,
                   TEXT("Deferred | F: switch rendering path | Space: orbit"));
        if (!g_hWnd)
            throw std::runtime_error("DayX_Deferred: Failed to create the window.");

        GraphicsEngine engine;
        engine.init(g_hWnd, FRAME_BUFFER_W, FRAME_BUFFER_H);
        auto& device = engine.getRhiDevice();
        auto& frame = engine.getRhiFrame();
        SkylineDebugger::ConfigureD3D12(D3D12::nativeFrameDevice(frame));
        const PassInitContext hdr{device, sceneAttachmentLayout(), frame.width(), frame.height()};
        Scene scene;
        Camera camera;
        SceneRenderer geometry(2);
        geometry.init(hdr, true);
        geometry.SetScene(&scene);
        geometry.SetCamera(&camera);
        const SceneLighting lighting{{-0.4f, 0.85f, -0.5f}, {1.0f, 0.94f, 0.82f}, 3.5f};
        geometry.SetLighting(lighting);

        const auto plane = scene.CreateEntity("Plane");
        Transform ground;
        ground.scale = Vector3(10, 10, 10);
        scene.SetLocalTransform(plane, ground);
        Renderable groundSurface;
        groundSurface.mesh = geometry.PlaneMesh();
        groundSurface.material = geometry.AddMaterial({{0.24f, 0.34f, 0.47f}, 0, 0.75f});
        groundSurface.localBounds = AABB({-0.5f, 0, -0.5f}, {0.5f, 0, 0.5f});
        scene.SetRenderable(plane, groundSurface);

        const auto cube = scene.CreateEntity("Cube");
        Transform block;
        block.position = Vector3(0, 1, 0);
        block.scale = Vector3(2, 2, 2);
        scene.SetLocalTransform(cube, block);
        Renderable cubeSurface;
        cubeSurface.mesh = geometry.CubeMesh();
        cubeSurface.material = geometry.AddMaterial({{0.95f, 0.36f, 0.12f}, 0.25f, 0.36f});
        cubeSurface.localBounds = AABB({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
        scene.SetRenderable(cube, cubeSurface);

        RenderGraphTexturePool pool(device);
        const Matrix worldToEnvironment = environmentFromYUpWorld();
        CloudSettings skySettings;
        skySettings.sunDirection = Vector3(-0.45f, 0.075f, 0.89f);
        worldToEnvironment.Apply3x3(skySettings.sunDirection);
        CommonPass sky(skySettings);
        sky.init(hdr);
        LightPass forwardSun(skySettings);
        forwardSun.init(hdr);
        DeferredLightingPass deferredLighting;
        deferredLighting.init(hdr);
        ToneMapPass toneMap({ToneMapOperator::Reinhard, 1.0f, true});
        toneMap.init({device, engine.getBackBufferLayout(), frame.width(), frame.height()});
        bool deferred = true;
        bool orbit = false;
        bool switchHeld = false;
        bool orbitHeld = false;
        float angle = 0.55f;
        auto last = std::chrono::steady_clock::now();

        while (dispatchWindowMessage())
        {
            const auto now = std::chrono::steady_clock::now();
            const float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
            last = now;
            const bool active = GetForegroundWindow() == g_hWnd;
            const auto down = [active](int key) { return active && (GetAsyncKeyState(key) & 0x8000) != 0; };
            const bool switchPath = down('F');
            const bool switchOrbit = down(VK_SPACE);
            if (switchPath && !switchHeld)
            {
                deferred = !deferred;
                SetWindowTextW(g_hWnd, deferred ? L"Deferred | F: switch rendering path | Space: orbit" :
                                                 L"Forward | F: switch rendering path | Space: orbit");
            }
            if (switchOrbit && !orbitHeld)
                orbit = !orbit;
            switchHeld = switchPath;
            orbitHeld = switchOrbit;
            if (orbit)
                angle += 0.35f * dt;

            const auto width = frame.width();
            const auto height = frame.height();
            if (width == 0 || height == 0)
                continue;
            camera.SetViewport(static_cast<float>(width), static_cast<float>(height));
            camera.transform = Transform::LookAt({7 * std::sin(angle), 4, -7 * std::cos(angle)}, {0, 1.4f, 0});

            RenderGraph graph(pool);
            RenderFrameResources resources;
            resources.view = {camera.ViewMatrix(), camera.ProjectionMatrix(), camera.transform.position,
                              worldToEnvironment, width, height};
            resources.sceneColor = graph.createTexture({"HDR scene color", width, height, sceneColorFormat});
            resources.sceneDepth = graph.createTexture({"Scene depth", width, height, sceneDepthFormat,
                RHI::TextureUsage::DepthStencil | RHI::TextureUsage::Sampled});
            resources.backBuffer = graph.importBackBuffer(width, height);

            struct ClearData {};
            graph.addPass<ClearData>("Clear scene", [&](RenderGraphBuilder& builder, ClearData&) {
                builder.setColorTarget(resources.sceneColor, std::array<float, 4>{});
                if (!deferred)
                    builder.setDepthTarget(resources.sceneDepth, RenderGraphDepthAccess::Write, 1.0f);
            }, [](const ClearData&, RenderGraphContext&) {});
            if (deferred)
            {
                const auto buffers = geometry.addGBufferPass(graph, resources);
                sky.addPasses(graph, resources);
                deferredLighting.addPass(graph, resources, buffers, lighting, skySettings);
            }
            else
            {
                geometry.addPasses(graph, resources);
                sky.addPasses(graph, resources);
                forwardSun.addPasses(graph, resources);
            }
            toneMap.addPasses(graph, resources);

            frame.begin();
            graph.execute(frame.commands(), frame.frameIndex());
            frame.end();
            frame.waitIdle();
            SkylineDebugger::LogD3D12Messages(D3D12::nativeFrameDevice(frame));
        }
        SkylineDebugger::Shutdown();
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error)
    {
        SkylineDebugger::ShowFatalError("Deferred rendering demo failed", error);
        SkylineDebugger::Shutdown();
        return EXIT_FAILURE;
    }
}
