#include "imgui_overlay_pass.h"

#include <stdexcept>

#include "graphics_engine.h"
#include "render_graph/render_graph.h"
#include "ui/imgui_system.h"

namespace Skyline
{
ImGuiOverlayPass::ImGuiOverlayPass(UI::ImGuiSystem& imgui) : m_imgui(imgui)
{
    if (!imgui.m_initialized)
        throw std::logic_error("ImGuiOverlayPass: Initialize ImGuiSystem before creating the overlay.");
}

void ImGuiOverlayPass::addPass(RenderGraph& graph, RenderGraphTexture backBuffer) const
{
    struct PassData {};
    graph.addPass<PassData>(
        "ImGui overlay",
        [backBuffer](RenderGraphBuilder& builder, PassData&) { builder.setColorTarget(backBuffer); },
        [&imgui = m_imgui](const PassData&, RenderGraphContext& context) {
            if (&context.commands != &imgui.m_graphicsEngine->getRhiFrame().commands())
                throw std::invalid_argument("ImGuiOverlayPass: The graph must use the ImGui system's frame commands.");
            imgui.render();
        });
}
}
