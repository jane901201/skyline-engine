#include "../rhi_example.h"
#include "backends/d3d12/d3d12_interop.h"
#include "graphics_engine.h"
#include "mesh.h"
#include "my_engine.h"
#include "render_pass/decal_pass.h"
#include "render_pass/render_view.h"
#include "render_pass/tone_map_pass.h"
#include "scene/decal.h"
#include "skyline_debugger.h"
#include "system.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <span>
#include <stdexcept>
#include <vector>

namespace
{
namespace RHI = Skyline::RHI;
using namespace DirectX;

struct ReceiverConstants
{
    Matrix worldViewProjection;
    Matrix world;
};
static_assert(sizeof(ReceiverConstants) == 128);

std::filesystem::path executableDirectory()
{
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size())
        throw std::runtime_error("DayX_Decal: Cannot locate the executable directory.");
    path.resize(length);
    return std::filesystem::path(path).parent_path();
}

std::shared_ptr<RHI::Texture> createArrowTexture(RHI::Device& device)
{
    constexpr std::uint32_t size = 256;
    std::vector<std::uint8_t> rgba(size * size * 4);
    for (std::uint32_t y = 0; y < size; ++y)
    {
        for (std::uint32_t x = 0; x < size; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) / size - 0.5f;
            const float v = (static_cast<float>(y) + 0.5f) / size - 0.5f;
            const float radius = std::sqrt(u * u + v * v);
            const bool ring = radius > 0.424f && radius < 0.458f;
            const bool arrowHead = v >= -0.30f && v <= 0.04f && std::abs(u) <= (v + 0.30f) * 0.76f;
            const bool arrowShaft = std::abs(u) <= 0.092f && v >= 0.0f && v <= 0.295f;
            const std::size_t index = (y * size + x) * 4;
            rgba[index] = 255;
            rgba[index + 1] = 140;
            rgba[index + 2] = 16;
            rgba[index + 3] = (ring || arrowHead || arrowShaft) ? 244 : 0;
        }
    }
    auto texture = device.createTexture({size, size});
    auto upload = device.createCommandContext();
    upload->begin();
    upload->uploadTexture(*texture, std::as_bytes(std::span{rgba}), size * 4);
    upload->submitAndWait();
    return texture;
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, LPWSTR commandLine, int show)
{
    try
    {
        using namespace Skyline;
        SkylineDebugger::Initialize("DayX_Decal");
        initWindow(instance, previous, commandLine, show,
                   TEXT("Projected Decal | Arrows: move | Q/E: rotate | D: toggle | Space: pause camera"));
        if (!g_hWnd)
            throw std::runtime_error("DayX_Decal: Failed to create the window.");

        GraphicsEngine engine;
        engine.init(g_hWnd, FRAME_BUFFER_W, FRAME_BUFFER_H);
        auto& device = engine.getRhiDevice();
        auto& frame = engine.getRhiFrame();
        SkylineDebugger::ConfigureD3D12(D3D12::nativeFrameDevice(frame));

        Mesh plane;
        plane.initFromFbxFile((executableDirectory() / "assets/fbx/Plane.fbx").string(), device);
        RHI::BindingLayoutDesc receiverLayoutDesc;
        receiverLayoutDesc.constantBuffers = {{0, 0, RHI::ShaderVisibility::Vertex}};
        auto receiverLayout = device.createBindingLayout(receiverLayoutDesc);
        const auto sceneLayout = sceneAttachmentLayout();
        auto receiverPipeline = Examples::graphics(device, *receiverLayout, sceneLayout,
            "assets/shaders/decal_receiver.hlsl", {{"POSITION", 0, RHI::Format::Rgb32Float}}, false, true);
        ReceiverConstants receiver{};
        receiver.world.MakeScaling(Vector3(6, 1, 6));
        auto receiverBuffer = Examples::constants(device, std::as_bytes(std::span{&receiver, 1}));
        auto receiverBindings = Examples::bindConstants(device, *receiverLayout, receiverBuffer);

        RenderGraphTexturePool pool(device);
        Scene scene;
        Decal decal(scene, {createArrowTexture(device), Vector3(3.2f, 3.2f, 0.6f)}, "Arrow decal");
        DecalPass decalPass;
        decalPass.init({device, sceneLayout, frame.width(), frame.height()});
        ToneMapPass toneMap({ToneMapOperator::None, 1.0f, true});
        toneMap.init({device, engine.getBackBufferLayout(), frame.width(), frame.height()});

        bool enabled = true;
        bool orbit = true;
        bool toggleHeld = false;
        bool pauseHeld = false;
        float cameraAngle = 0.5f;
        float projectorAngle = 0;
        float projectX = 0, projectZ = 0;
        auto last = std::chrono::steady_clock::now();
        while (dispatchWindowMessage())
        {
            const auto now = std::chrono::steady_clock::now();
            const float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
            last = now;
            const bool active = GetForegroundWindow() == g_hWnd;
            auto down = [active](int key) { return active && (GetAsyncKeyState(key) & 0x8000) != 0; };
            const bool toggle = down('D'), pause = down(VK_SPACE);
            if (toggle && !toggleHeld)
            {
                enabled = !enabled;
                decal.SetVisible(enabled);
            }
            if (pause && !pauseHeld)
                orbit = !orbit;
            toggleHeld = toggle;
            pauseHeld = pause;
            projectX = std::clamp(projectX + (down(VK_RIGHT) - down(VK_LEFT)) * 2.0f * dt, -4.5f, 4.5f);
            projectZ = std::clamp(projectZ + (down(VK_UP) - down(VK_DOWN)) * 2.0f * dt, -4.5f, 4.5f);
            projectorAngle += (down('E') - down('Q')) * dt;
            if (orbit)
                cameraAngle += 0.22f * dt;

            const auto width = frame.width(), height = frame.height();
            if (width == 0 || height == 0)
                continue;

            RenderFrameResources resources;
            auto& view = resources.view;
            view.width = width;
            view.height = height;
            view.position = Vector3(9.0f * std::sin(cameraAngle), 6.5f, -9.0f * std::cos(cameraAngle));
            view.view.MakeLookAt(view.position, Vector3(0, 0, 0), Vector3(0, 1, 0));
            view.projection.MakeProjectionMatrix(XMConvertToRadians(52.0f),
                static_cast<float>(width) / static_cast<float>(height), 0.1f, 100.0f);
            receiver.worldViewProjection = receiver.world * view.view * view.projection;
            receiverBuffer->write(0, std::as_bytes(std::span{&receiver, 1}));

            decal.SetLocalTransform(Transform::LookAt(Vector3(projectX, 0, projectZ), Vector3(projectX, -1, projectZ),
                                                       Vector3(std::sin(projectorAngle), 0, std::cos(projectorAngle))));

            RenderGraph graph(pool);
            resources.sceneColor = graph.createTexture({"Decal scene color", width, height, sceneColorFormat,
                RHI::TextureUsage::RenderTarget | RHI::TextureUsage::Sampled});
            resources.sceneDepth = graph.createTexture({"Decal scene depth", width, height, sceneDepthFormat,
                RHI::TextureUsage::DepthStencil | RHI::TextureUsage::Sampled});
            resources.backBuffer = graph.importBackBuffer(width, height);
            struct OpaqueData {};
            graph.addPass<OpaqueData>("Draw Plane.fbx",
                [&](RenderGraphBuilder& builder, OpaqueData&) {
                    builder.setColorTarget(resources.sceneColor, std::array<float, 4>{});
                    builder.setDepthTarget(resources.sceneDepth, RenderGraphDepthAccess::Write, 1.0f);
                },
                [&](const OpaqueData&, RenderGraphContext& context) {
                    context.commands.setPipeline(*receiverPipeline);
                    context.commands.setBindingSet(*receiverBindings);
                    plane.draw(context.commands);
                });
            decalPass.addSceneDecals(graph, resources, scene);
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
        SkylineDebugger::ShowFatalError("Projected decal demo failed", error);
        SkylineDebugger::Shutdown();
        return EXIT_FAILURE;
    }
}
