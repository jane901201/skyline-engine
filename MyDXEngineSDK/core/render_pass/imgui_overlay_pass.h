#pragma once

#include "skyline_api.h"

namespace Skyline
{
class RenderGraph;
struct RenderGraphTexture;

namespace UI
{
class ImGuiSystem;
}

class SKYLINE_API ImGuiOverlayPass
{
  public:
    /// ImGui 必須已初始化，且在此 Pass 執行期間保持有效。
    explicit ImGuiOverlayPass(UI::ImGuiSystem& imgui);

    /// 在既有 Back Buffer 上繪製，不清除先前的畫面；應登記為最後一個繪製 Pass。
    /// 執行前，呼叫端須先開始 ImGui 影格並建立介面內容。
    void addPass(RenderGraph& graph, RenderGraphTexture backBuffer) const;

  private:
    UI::ImGuiSystem& m_imgui;
};
}
