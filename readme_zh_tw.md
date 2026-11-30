# SkylineEngine

[English](README.md) · **繁體中文** · [日本語](readme_ja.md)

SkylineEngine 是一個以 C++20 和 Direct3D 12 開發的引擎專案。

![體積雲練習](docs/media/dayx_cloud.gif)

## 為什麼做這個專案

現在有不少開發工作可以交給AI處理。實際用過高階的AI模型之後，更加體會到它能幫忙做多少事，
不過也意識到有多少地方仍然需要人的判斷。也因此想要有專案可以來試驗新技術。


## 目前狀況

引擎仍在開發中。目前的內容為參考 UE、Unity、Godot 等等常見的引擎架構，來做出相關的架構。

## Toolchain

- **Core & Graphics** · C++20, Direct3D 12, HLSL, DXC
- **Build & Dependencies** · MSVC, CMake, Ninja, vcpkg
- **Third-Party Libraries** · Dear ImGui, Assimp, Jolt Physics, miniaudio
- **Testing & Profiling** · Catch2, CTest, Tracy

## 在 Windows 上建置範例

在 x64 Visual Studio Developer PowerShell 中切換至儲存庫根目錄。建置需要 MSVC、Windows SDK、CMake 3.25 以上版本和 Ninja。

```powershell
git submodule update --init --recursive
.\vcpkg\bootstrap-vcpkg.bat -disableMetrics
cmake --preset x64-Debug
cmake --build out/build/x64-Debug --target DayX_CloudDusk
Set-Location out/build/x64-Debug/bin
.\DayX_CloudDusk.exe
```

## 未來目標

- **AI 整合** · 探索 AI 能如何協助開發與編輯器工作，先從產出容易檢查與驗證的流程做起。
- **角色綁定（Rigging）** · 延伸現有的骨架動畫功能，探索角色綁定流程，先從編輯器中的骨架檢視與動畫預覽做起。
- **累積引擎知識** · 繼續研究相關引擎的架構。
