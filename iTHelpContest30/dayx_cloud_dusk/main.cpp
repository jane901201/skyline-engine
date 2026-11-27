#include "backends/d3d12/d3d12_interop.h"
#include <cstdlib>
#include <exception>

#include "graphics_engine.h"
#include "my_engine.h"
#include "render_pass/renderer.h"
#include "skyline_debugger.h"
#include "system.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, LPWSTR commandLine, int showCommand)
{
    try
    {
        SkylineDebugger::Initialize("DayX_CloudDusk");

        initWindow(instance, previous, commandLine, showCommand, TEXT("DayX_CloudDusk"));

        GraphicsEngine graphicsEngine;
        graphicsEngine.init(g_hWnd, FRAME_BUFFER_W, FRAME_BUFFER_H);

        SkylineDebugger::ConfigureD3D12(Skyline::D3D12::nativeFrameDevice(graphicsEngine.getRhiFrame()));

        Renderer renderer(graphicsEngine);
        //設定雲相關的參數
        CloudSettings cloudSettings;
        cloudSettings.cloudCount = 128;
        // 將雲層抬高，讓相機從地面仰望雲底，地平線附近留出晴空
        cloudSettings.bottomHeight = 30.0f;
        cloudSettings.topHeight = 45.0f;
        cloudSettings.cellSize = 4.5f;
        cloudSettings.densityScale = 0.18f;
        cloudSettings.speed = 0.7f;
        cloudSettings.rayMarchSteps = 48;
        cloudSettings.extinction = 0.22f;
        cloudSettings.color = Vector3(1.0f, 1.0f, 1.0f);
        cloudSettings.coverage = 0.62f;
        cloudSettings.densityMultiplier = 1.4f;
        cloudSettings.baseNoiseScale = 0.015f;
        cloudSettings.detailNoiseScale = 0.08f;
        // 降低邊緣侵蝕並加寬覆蓋遮罩，模擬長時間曝光下柔和的雲
        cloudSettings.detailErosion = 0.08f;
        cloudSettings.coverageSoftness = 0.3f;
        cloudSettings.bottomFadeDistance = 4.0f;
        cloudSettings.topFadeDistance = 5.0f;
        // 提高光線吸收，讓厚雲與薄雲之間產生明暗對比
        cloudSettings.lightAbsorption = 0.6f;
        cloudSettings.noiseIterations = 4;
        cloudSettings.lightMarchSteps = 3;
        cloudSettings.lightStepSize = 5.0f;

        // 太陽位於地平線下，圓盤不可見，藍紫色餘光由斜下方照亮雲底，讓相鄰雲團互相遮蔽
        cloudSettings.sunDirection = Vector3(0.48f, 0.87f, -0.25f);
        cloudSettings.sunColor = Vector3(0.62f, 0.60f, 1.0f);
        cloudSettings.sunIntensity = 2.0f;
        cloudSettings.lightFacingStrength = 1.0f;

        // 雲的陰影由深藍色天空光決定
        cloudSettings.ambientBottomColor = Vector3(0.03f, 0.20f, 0.55f);
        cloudSettings.ambientTopColor = Vector3(0.03f, 0.16f, 0.45f);

        // 藍調時刻的天空：深海軍藍天頂、鈷藍地平線，以及太陽方位的橘粉色光暈
        cloudSettings.skyHorizonColor = Vector3(0.02f, 0.22f, 0.50f);
        cloudSettings.skyZenithColor = Vector3(0.01f, 0.10f, 0.28f);
        cloudSettings.skyGradientExponent = 0.6f;
        cloudSettings.sunGlowColor = Vector3(0.95f, 0.66f, 0.55f);
        cloudSettings.sunGlowIntensity = 3.0f;

        // 以 Noise 產生山脈剪影，遮住光暈的下半部並在水面形成倒影
        cloudSettings.mountainHeight = 0.2f;
        cloudSettings.mountainColor = Vector3(0.01f, 0.03f, 0.08f);
        cloudSettings.mountainSeed = 0.0f;
        cloudSettings.sunGlowSharpness = 40.0f;
        cloudSettings.sunGlowHeightFalloff = 12.0f;

        // 相機放在接近地面的位置並向上仰約 22 度
        cloudSettings.cameraPosition = Vector3(0.0f, -5.0f, 1.5f);
        cloudSettings.cameraTarget = Vector3(0.0f, -4.073f, 1.875f);
        renderer.setCloudSettings(cloudSettings);
        renderer.init();

        while (dispatchWindowMessage())
        {
            graphicsEngine.beginRender();
            renderer.render();
            graphicsEngine.endRender();

            SkylineDebugger::LogD3D12Messages(Skyline::D3D12::nativeFrameDevice(graphicsEngine.getRhiFrame()));
        }

        SkylineDebugger::Shutdown();
        return EXIT_SUCCESS;
    }
    catch (const std::exception& error)
    {
        SkylineDebugger::ShowFatalError("DayX_CloudDusk initialization failed", error);
        SkylineDebugger::Shutdown();
        return EXIT_FAILURE;
    }
    catch (...)
    {
        SkylineDebugger::ShowFatalError("DayX_CloudDusk initialization failed", "An unknown fatal error occurred.");
        SkylineDebugger::Shutdown();
        return EXIT_FAILURE;
    }
}
