#include "../rhi_example.h"
#include "backends/d3d12/d3d12_interop.h"
#include "graphics_engine.h"
#include "mesh.h"
#include "my_engine.h"
#include "skyline_debugger.h"
#include "system.h"
#include <DirectXMath.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <span>
#include <stdexcept>

using namespace Skyline::RHI;
namespace
{
// 與模型及後處理的 HLSL 常數配置保持一致。
struct TransformConstants { DirectX::XMFLOAT4X4 worldViewProjection, world; };
struct PostConstants
{
    float width, height, thickness = 3.0f, glowStrength = 2.0f;
    DirectX::XMFLOAT4 color{0.05f, 0.8f, 1.0f, 1.0f};
    std::uint32_t mode = 0;
    float glowSpacing = 2.0f;
    float padding[2]{};
};
static_assert(sizeof(TransformConstants) == 128);
static_assert(sizeof(PostConstants) == 48);

std::filesystem::path executableDirectory()
{
    std::array<wchar_t, 32768> path{};
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size())
        throw std::runtime_error("Cannot locate the executable directory.");
    return std::filesystem::path(path.data()).parent_path();
}

struct Targets
{
    std::shared_ptr<Skyline::RHI::Texture> scene, mask, outline, blur, depth;
    std::array<std::unique_ptr<BindingSet>, 3> bindings;
    std::uint32_t width = 0, height = 0;
};

Targets createTargets(Device& device, const BindingLayout& layout,
                      const std::array<std::shared_ptr<BufferView>, 3>& constants,
                      Format sceneFormat, std::uint32_t width, std::uint32_t height)
{
    Targets result;
    result.width = width;
    result.height = height;
    auto color = [&](Format format, const char* name) {
        return device.createTexture({width, height, format, TextureUsage::RenderTarget | TextureUsage::Sampled,
                                     ResourceState::RenderTarget, name});
    };
    result.scene = color(sceneFormat, "Outline scene");
    result.mask = color(Format::Rgba8Unorm, "Cube mask");
    result.outline = color(Format::Rgba8Unorm, "Sharp outline");
    result.blur = color(Format::Rgba8Unorm, "Horizontal glow");
    result.depth = device.createTexture({width, height, Format::D32Float, TextureUsage::DepthStencil,
                                        ResourceState::DepthWrite, "Cube depth"});
    const std::array<std::shared_ptr<Skyline::RHI::Texture>, 3> inputs{result.mask, result.outline, result.blur};
    for (std::size_t i = 0; i < result.bindings.size(); ++i)
    {
        BindingSetDesc desc;
        desc.layout = &layout;
        desc.buffers = {{0, 0, constants[i]}};
        desc.textures = {{0, 0, device.createTextureView(result.scene)},
                         {1, 0, device.createTextureView(inputs[i])},
                         {2, 0, device.createTextureView(i == 2 ? result.outline : result.mask)}};
        result.bindings[i] = device.createBindingSet(desc);
    }
    return result;
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, LPWSTR commandLine, int show)
{
    try
    {
        SkylineDebugger::Initialize("DayX_FbxOutline");
        initWindow(instance, previous, commandLine, show,
                   TEXT("Cube Outline | Up/Down: thickness | G: glow | C: color | Space: pause"));
        if (!g_hWnd) throw std::runtime_error("Failed to create the outline demo window.");
        GraphicsEngine engine;
        engine.init(g_hWnd, FRAME_BUFFER_W, FRAME_BUFFER_H);
        auto& device = engine.getRhiDevice();
        auto& frame = engine.getRhiFrame();
        SkylineDebugger::ConfigureD3D12(Skyline::D3D12::nativeFrameDevice(frame));
        const auto assets = executableDirectory() / "assets";
        const auto modelShader = (assets / "shaders/fbx_outline_model.hlsl").string();
        const auto postShader = (assets / "shaders/fbx_outline_post.hlsl").string();
        Mesh cube;
        cube.initFromFbxFile((assets / "fbx/Cube.fbx").string(), device);

        BindingLayoutDesc modelDesc;
        modelDesc.constantBuffers = {{0}};
        auto modelLayout = device.createBindingLayout(modelDesc);
        BindingLayoutDesc postDesc;
        postDesc.constantBuffers = {{0, 0, ShaderVisibility::Pixel}};
        postDesc.resources = {{BindingType::SampledResource, 0, 3}};
        postDesc.samplers = {{0, 0, ShaderVisibility::Pixel, SamplerFilter::Linear,
                              AddressMode::Clamp, AddressMode::Clamp, AddressMode::Clamp}};
        auto postLayout = device.createBindingLayout(postDesc);
        const auto backLayout = engine.getBackBufferLayout();
        AttachmentLayout sceneLayout{};
        sceneLayout.colorCount = 1;
        sceneLayout.colorFormats[0] = backLayout.colorFormats[0];
        sceneLayout.depthFormat = Format::D32Float;
        auto maskLayout = sceneLayout;
        maskLayout.colorFormats[0] = Format::Rgba8Unorm;
        auto effectLayout = maskLayout;
        effectLayout.depthFormat = Format::Unknown;
        const std::vector<VertexAttribute> vertices{
            {"POSITION", 0, Format::Rgb32Float, 0, offsetof(MeshVertex, position)},
            {"NORMAL", 0, Format::Rgb32Float, 0, offsetof(MeshVertex, normal)}};
        auto scenePipeline = Skyline::Examples::graphics(device, *modelLayout, sceneLayout, modelShader.c_str(), vertices, false, true);
        // 遮罩使用相同頂點轉換，改以獨立像素入口輸出白色。
        auto vs = device.createShader({modelShader, "VSMain", ShaderStage::Vertex});
        auto ps = device.createShader({modelShader, "PSMask", ShaderStage::Pixel});
        auto maskDesc = GraphicsPipelineDesc::fullscreen();
        maskDesc.vertexShader = vs.get(); maskDesc.pixelShader = ps.get();
        maskDesc.bindingLayout = modelLayout.get(); maskDesc.attachments = maskLayout;
        maskDesc.vertexInput = vertices; maskDesc.depth.test = true; maskDesc.depth.write = true;
        auto maskPipeline = device.createGraphicsPipeline(maskDesc);
        auto effectPipeline = Skyline::Examples::graphics(device, *postLayout, effectLayout, postShader.c_str());
        auto compositePipeline = Skyline::Examples::graphics(device, *postLayout, backLayout, postShader.c_str());
        TransformConstants transform{};
        auto transformBuffer = Skyline::Examples::constants(device, std::as_bytes(std::span{&transform, 1}));
        auto modelBindings = Skyline::Examples::bindConstants(device, *modelLayout, transformBuffer);
        PostConstants settings{};
        std::array<std::shared_ptr<Buffer>, 3> postBuffers;
        std::array<std::shared_ptr<BufferView>, 3> postViews;
        for (std::size_t i = 0; i < postBuffers.size(); ++i)
        {
            postBuffers[i] = Skyline::Examples::constants(device, std::as_bytes(std::span{&settings, 1}));
            postViews[i] = device.createBufferView(postBuffers[i], {BindingType::ConstantBuffer, 0, sizeof(PostConstants)});
        }
        Targets targets;
        auto last = std::chrono::steady_clock::now();
        float angle = 0.0f;
        bool paused = false, glow = true;
        std::array<bool, 256> held{};
        unsigned palette = 0;
        const std::array<DirectX::XMFLOAT4, 3> colors{{{0.05f, 0.8f, 1, 1}, {1, 0.3f, 0.05f, 1}, {0.65f, 0.15f, 1, 1}}};
        while (dispatchWindowMessage())
        {
            const auto now = std::chrono::steady_clock::now();
            const float dt = std::chrono::duration<float>(now - last).count();
            last = now;
            auto pressed = [&](int key) {
                const bool down = GetForegroundWindow() == g_hWnd && (GetAsyncKeyState(key) & 0x8000) != 0;
                const bool edge = down && !held[key]; held[key] = down; return edge;
            };
            if (pressed(VK_SPACE)) paused = !paused;
            if (pressed('G')) glow = !glow;
            if (pressed('C')) palette = (palette + 1) % colors.size();
            if (pressed(VK_UP)) settings.thickness = (std::min)(settings.thickness + 1.0f, 12.0f);
            if (pressed(VK_DOWN)) settings.thickness = (std::max)(settings.thickness - 1.0f, 1.0f);
            if (!paused) angle += (std::min)(dt, 0.1f) * 0.5f;
            const auto width = frame.width(), height = frame.height();
            if (width == 0 || height == 0) continue;
            if (targets.width != width || targets.height != height)
            {
                frame.waitIdle();
                targets = createTargets(device, *postLayout, postViews, sceneLayout.colorFormats[0], width, height);
            }
            using namespace DirectX;
            const auto world = XMMatrixRotationY(angle) * XMMatrixRotationX(0.2f);
            const auto view = XMMatrixLookAtLH(XMVectorSet(0, 2.25f, -7.5f, 1), XMVectorZero(), XMVectorSet(0, 1, 0, 0));
            const auto projection = XMMatrixPerspectiveFovLH(XMConvertToRadians(60.0f), float(width) / float(height), 0.1f, 100.0f);
            XMStoreFloat4x4(&transform.worldViewProjection, world * view * projection);
            XMStoreFloat4x4(&transform.world, world);
            // 此範例每幀同步完成後才覆寫上傳常數。
            transformBuffer->write(0, std::as_bytes(std::span{&transform, 1}));
            settings.width = float(width); settings.height = float(height);
            settings.color = colors[palette]; settings.glowStrength = glow ? 2.0f : 0.0f;
            for (std::uint32_t i = 0; i < 3; ++i)
            {
                settings.mode = i;
                postBuffers[i]->write(0, std::as_bytes(std::span{&settings, 1}));
            }
            frame.begin();
            auto& commands = frame.commands();
            const Viewport viewport{0, 0, float(width), float(height)};
            const Scissor scissor{0, 0, static_cast<std::int32_t>(width), static_cast<std::int32_t>(height)};
            auto drawModel = [&](Skyline::RHI::Texture& target, const Pipeline& pipeline) {
                commands.transition(target, ResourceState::RenderTarget);
                commands.setRenderTarget(target, targets.depth.get());
                commands.setViewport(viewport, scissor);
                commands.clearColor(target, {0, 0, 0, 0});
                commands.clearDepth(*targets.depth);
                commands.setPipeline(pipeline); commands.setBindingSet(*modelBindings); cube.draw(commands);
                commands.transition(target, ResourceState::ShaderRead);
            };
            drawModel(*targets.scene, *scenePipeline);
            drawModel(*targets.mask, *maskPipeline);
            const std::array<std::shared_ptr<Skyline::RHI::Texture>, 2> outputs{targets.outline, targets.blur};
            for (std::size_t i = 0; i < outputs.size(); ++i)
            {
                commands.transition(*outputs[i], ResourceState::RenderTarget);
                commands.setRenderTarget(*outputs[i]); commands.setViewport(viewport, scissor);
                commands.setPipeline(*effectPipeline); commands.setBindingSet(*targets.bindings[i]); commands.draw(3);
                commands.transition(*outputs[i], ResourceState::ShaderRead);
            }
            commands.setBackBufferTarget(); commands.setViewport(viewport, scissor);
            commands.setPipeline(*compositePipeline); commands.setBindingSet(*targets.bindings[2]); commands.draw(3);
            frame.end();
            frame.waitIdle();
            SkylineDebugger::LogD3D12Messages(Skyline::D3D12::nativeFrameDevice(frame));
        }
        SkylineDebugger::Shutdown();
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error)
    {
        SkylineDebugger::ShowFatalError("FBX outline demo failed", error);
        SkylineDebugger::Shutdown();
        return EXIT_FAILURE;
    }
}
