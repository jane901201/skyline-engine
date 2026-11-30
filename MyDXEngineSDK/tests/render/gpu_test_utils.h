#pragma once

#include <catch2/catch_test_macros.hpp>
#include "backends/d3d12/d3d12_device.h"
#include <dxgi1_6.h>
#include <stdexcept>
#include <string_view>

namespace RenderTest
{
// 僅測試程式讀取環境設定；SDK 初始化透過明確參數選擇裝置。
inline Skyline::RHI::AdapterPreference adapterPreference()
{
    char value[32]{};
    const DWORD length = GetEnvironmentVariableA("SKYLINE_TEST_ADAPTER", value, sizeof(value));
    if (length == 0)
        return Skyline::RHI::AdapterPreference::Hardware;
    if (length < sizeof(value))
    {
        if (std::string_view(value) == "warp")
            return Skyline::RHI::AdapterPreference::Software;
        if (std::string_view(value) == "hardware")
            return Skyline::RHI::AdapterPreference::Hardware;
    }
    throw std::invalid_argument("SKYLINE_TEST_ADAPTER must be hardware or warp.");
}

inline void checkAdapter(ID3D12Device& device)
{
    if (adapterPreference() != Skyline::RHI::AdapterPreference::Software)
        return;
    Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
    REQUIRE(SUCCEEDED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))));
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    REQUIRE(SUCCEEDED(factory->EnumAdapterByLuid(device.GetAdapterLuid(), IID_PPV_ARGS(&adapter))));
    DXGI_ADAPTER_DESC1 desc{};
    REQUIRE(SUCCEEDED(adapter->GetDesc1(&desc)));
    REQUIRE((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0);
}

inline Microsoft::WRL::ComPtr<ID3D12Device> createNativeDevice(D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_12_0)
{
    auto device = Skyline::D3D12::createNativeDevice(adapterPreference(), level);
    checkAdapter(*device.Get());
    return device;
}
}
