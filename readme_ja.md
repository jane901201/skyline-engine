# SkylineEngine

[English](README.md) · [繁體中文](readme_zh_tw.md) · **日本語**

SkylineEngine は、C++20 と Direct3D 12 を使ったゲームエンジンの個人研究プロジェクトです。
エンジン開発の実践的な知識を蓄え、新しい技術を小さなデモで実際に動かして試すために始めました。

![ボリューム雲](docs/media/dayx_cloud.gif)

## このプロジェクトを始めた理由

現在、開発業務の多くをAIに任せられるようになっています。
実際に高度なAIモデルを活用する中で、AIがどれほど多くのことをこなせるのかを実感すると同時に、
依然として人間の判断が必要な場面も多いことに気づきました。
こうした経験から、新しい技術を試し、検証できるプロジェクトに取り組みたいと考えるようになりました。

## 現在の状況

現在、エンジンは開発中です。Unreal Engine、Unity、Godot などの主要なゲームエンジンのアーキテクチャを参考にしながら、
設計・実装を進めています。

## ツールチェーン

- **Core & Graphics** · C++20, Direct3D 12, HLSL, DXC
- **Build & Dependencies** · MSVC, CMake, Ninja, vcpkg
- **Third-Party Libraries** · Dear ImGui, Assimp, Jolt Physics, miniaudio
- **Testing & Profiling** · Catch2, CTest, Tracy

## Windows でデモをビルドする

x64 Visual Studio Developer PowerShell でリポジトリのルートに移動します。ビルドには MSVC、Windows SDK、CMake 3.25 以降、Ninja が必要です。

```powershell
git submodule update --init --recursive
.\vcpkg\bootstrap-vcpkg.bat -disableMetrics
cmake --preset x64-Debug
cmake --build out/build/x64-Debug --target DayX_CloudDusk
Set-Location out/build/x64-Debug/bin
.\DayX_CloudDusk.exe
```

## 今後の目標

- **AI の組み込み** · 開発作業やエディターの操作を AI でどう支援できるか探ります。まずは、出力を確認・検証しやすい作業から試します。
- **リギング** · 既存のスケルタルアニメーションを土台に、キャラクターのリギングに必要な作業の流れを探ります。まずはエディターでのスケルトンの確認とアニメーションのプレビューから取り組みます。
- **エンジン開発の知識を蓄積する** · 既存のゲームエンジンのアーキテクチャについて、引き続き研究を進める。
