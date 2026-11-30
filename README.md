# SkylineEngine

**English** · [繁體中文](readme_zh_tw.md) · [日本語](readme_ja.md)

SkylineEngine is a personal game engine R&D project, built with C++20 and Direct3D 12.
I started it to build up practical engine knowledge
and give myself a place to try new techniques in small demos. 

![Volumetric clouds drifting across the sky in the DayX_Cloud demo](docs/media/dayx_cloud.gif)

## Why I’m building it

Today, many development tasks can be delegated to AI. 

After working with advanced AI models firsthand, I gained a deeper appreciation of how much they can accomplish, 
while also recognizing how many aspects of development still require human judgment. 

This motivated me to pursue a project where I could experiment with new technologies.

## Current status

The engine is currently under development. 
Its architecture is being designed with reference to established game engines 
such as Unreal Engine, Unity, and Godot.

## Toolchain

- **Core & Graphics** · C++20, Direct3D 12, HLSL, DXC
- **Build & Dependencies** · MSVC, CMake, Ninja, vcpkg
- **Third-Party Libraries** · Dear ImGui, Assimp, Jolt Physics, miniaudio
- **Testing & Profiling** · Catch2, CTest, Tracy

## Build a demo on Windows

From the repository root in an x64 Visual Studio Developer PowerShell, use MSVC, a Windows SDK, CMake 3.25 or newer, and Ninja.

```powershell
git submodule update --init --recursive
.\vcpkg\bootstrap-vcpkg.bat -disableMetrics
cmake --preset x64-Debug
cmake --build out/build/x64-Debug --target DayX_CloudDusk
Set-Location out/build/x64-Debug/bin
.\DayX_CloudDusk.exe
```

## Future goals

- **AI integration** · Explore how AI can help with development and editor tasks. Start with workflows where the output is easy to inspect and verify.
- **Rigging** · Build on the skeletal animation code to explore a character rigging workflow, starting with inspecting skeletons and previewing animation in the editor.
- **Engine knowledge** · Continue studying the architecture of existing game engines.
