#include <directx/d3d12.h>

// 明確載入隨測試部署的 Agility Runtime，避免依賴執行機器的系統 D3D12 版本。
extern "C"
{
__declspec(dllexport) extern const UINT D3D12SDKVersion = D3D12_SDK_VERSION;
__declspec(dllexport) extern const char* D3D12SDKPath = ".\\d3d12\\";
}
