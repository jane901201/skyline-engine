#pragma once

#include "rhi/device.h"
#include <directx/d3d12.h>
#include <wrl/client.h>

namespace Skyline::D3D12
{
// 軟體模式以 DXGI WARP Adapter 建立裝置，失敗時明確丟出例外。
SKYLINE_API Microsoft::WRL::ComPtr<ID3D12Device> createNativeDevice(
    RHI::AdapterPreference adapter, D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_12_0);

// 暫時共用 GraphicsEngine 建立的裝置；RHI 後端持有自己的 COM 參考。
SKYLINE_API std::unique_ptr<RHI::Device> createDevice(ID3D12Device& device);
}
