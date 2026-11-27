#pragma once
#include "skyline_api.h"

#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "rhi/command_context.h"
#include "rhi/device.h"

namespace Skyline
{
/// Render Graph 內部資源的代號；只在建立它的 RenderGraph 內有效
struct RenderGraphTexture
{
    static constexpr std::uint32_t invalidIndex = (std::numeric_limits<std::uint32_t>::max)();
    std::uint32_t index = invalidIndex;

    [[nodiscard]] bool isValid() const noexcept
    {
        return index != invalidIndex;
    }
};

/// 由 Render Graph 管理生命週期的暫存貼圖描述
struct RenderGraphTextureDesc
{
    std::string name = "Render graph texture";
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    RHI::Format format = RHI::Format::Rgba16Float;
    RHI::TextureUsage usage = RHI::TextureUsage::RenderTarget | RHI::TextureUsage::Sampled;
};

/// 深度附件的用途：Write 允許寫入與清除，ReadOnly 只做深度測試
enum class RenderGraphDepthAccess
{
    Write,
    ReadOnly
};

/// <summary>
/// 跨影格重複使用暫存貼圖的資源池。
/// 每個影格 acquire 相同描述的貼圖時優先取回上一影格的實體；本影格沒用到的貼圖在 endFrame 釋放。
/// </summary>
class SKYLINE_API RenderGraphTexturePool
{
  public:
    explicit RenderGraphTexturePool(RHI::Device& device) : m_device(&device) {}

    RenderGraphTexturePool(const RenderGraphTexturePool&) = delete;
    RenderGraphTexturePool& operator=(const RenderGraphTexturePool&) = delete;

    [[nodiscard]] std::shared_ptr<RHI::Texture> acquire(const RenderGraphTextureDesc& desc);
    void endFrame();

    [[nodiscard]] std::size_t textureCount() const noexcept
    {
        return m_entries.size();
    }

  private:
    struct Entry
    {
        RenderGraphTextureDesc desc;
        std::shared_ptr<RHI::Texture> texture;
        bool used = false;
    };

    RHI::Device* m_device;
    std::vector<Entry> m_entries;
};

class RenderGraph;

/// Pass 宣告階段使用：宣告此 Pass 會讀寫哪些資源，Render Graph 依此插入狀態轉換
class SKYLINE_API RenderGraphBuilder
{
  public:
    RenderGraphTexture createTexture(const RenderGraphTextureDesc& desc);

    /// 以 Shader Resource 讀取（SRV）
    void read(RenderGraphTexture texture);
    /// 以 Unordered Access 讀寫（UAV）
    void readWrite(RenderGraphTexture texture);
    /// 設定顏色附件；clearColor 有值時在 Pass 開始前清除
    void setColorTarget(RenderGraphTexture texture, std::optional<std::array<float, 4>> clearColor = std::nullopt);
    /// 依宣告順序指定 SV_Target0、SV_Target1 等輸出位置。
    void addColorTarget(RenderGraphTexture texture, std::optional<std::array<float, 4>> clearColor = std::nullopt);
    /// 設定深度附件；clearDepth 只能搭配 RenderGraphDepthAccess::Write
    void setDepthTarget(RenderGraphTexture texture, RenderGraphDepthAccess access,
                        std::optional<float> clearDepth = std::nullopt);

  private:
    friend class RenderGraph;
    RenderGraphBuilder(RenderGraph& graph, std::size_t pass) : m_graph(&graph), m_pass(pass) {}

    RenderGraph* m_graph;
    std::size_t m_pass;
};

/// Pass 執行階段使用：取得命令介面與本 Pass 宣告過的資源
class SKYLINE_API RenderGraphContext
{
  public:
    RHI::CommandContext& commands;
    std::uint32_t frameIndex;

    /// 只能取得本 Pass 宣告過的貼圖；Back Buffer 沒有 RHI 貼圖物件，無法取得
    [[nodiscard]] const std::shared_ptr<RHI::Texture>& texture(RenderGraphTexture handle) const;

  private:
    friend class RenderGraph;
    RenderGraphContext(RHI::CommandContext& commandContext, std::uint32_t index, const RenderGraph& graph,
                       std::size_t pass)
        : commands(commandContext), frameIndex(index), m_graph(&graph), m_pass(pass)
    {
    }

    const RenderGraph* m_graph;
    std::size_t m_pass;
};

/// <summary>
/// 單一影格的 Render Graph（概念對應 Unity URP 的 RenderGraph.AddRasterRenderPass）。
/// </summary>
/// <remarks>
/// 使用方式：
///   1. 每個影格建立一個 RenderGraph，以 createTexture / importTexture / importBackBuffer 取得資源代號
///   2. addPass(name, setup, execute)：setup 透過 RenderGraphBuilder 宣告讀寫，execute 記錄命令
///   3. execute(commands, frameIndex)：依加入順序執行，自動配置暫存貼圖、插入狀態轉換、綁定附件與 Viewport
/// 目前不重新排序也不剔除 Pass；引擎每影格等待 GPU 完成，因此暫存貼圖不做記憶體別名。
/// </remarks>
class SKYLINE_API RenderGraph
{
  public:
    explicit RenderGraph(RenderGraphTexturePool& pool) : m_pool(&pool) {}

    RenderGraph(const RenderGraph&) = delete;
    RenderGraph& operator=(const RenderGraph&) = delete;

    RenderGraphTexture createTexture(const RenderGraphTextureDesc& desc);
    /// 匯入外部擁有的貼圖，Render Graph 不管理其生命週期
    RenderGraphTexture importTexture(std::shared_ptr<RHI::Texture> texture);
    /// 匯入目前影格的交換鏈 Back Buffer，只能作為顏色附件
    RenderGraphTexture importBackBuffer(std::uint32_t width, std::uint32_t height);

    [[nodiscard]] const RenderGraphTextureDesc& description(RenderGraphTexture handle) const;

    template <typename PassData, typename Setup, typename Execute>
    const PassData& addPass(std::string name, Setup&& setup, Execute&& execute)
    {
        const std::size_t index = beginPass(std::move(name));
        auto data = std::make_shared<PassData>();
        RenderGraphBuilder builder(*this, index);
        setup(builder, *data);
        m_passes[index].execute = [data, run = std::forward<Execute>(execute)](RenderGraphContext& context) {
            run(static_cast<const PassData&>(*data), context);
        };
        return *data;
    }

    void execute(RHI::CommandContext& commands, std::uint32_t frameIndex);

    [[nodiscard]] std::vector<std::string> passNames() const;

  private:
    friend class RenderGraphBuilder;
    friend class RenderGraphContext;

    struct TextureEntry
    {
        RenderGraphTextureDesc desc;
        std::shared_ptr<RHI::Texture> texture;
        bool transient = false;
        bool backBuffer = false;
        bool produced = false;
    };

    struct Access
    {
        RenderGraphTexture texture;
        RHI::ResourceState state;
    };

    struct ColorTarget
    {
        RenderGraphTexture texture;
        std::optional<std::array<float, 4>> clear;
    };

    struct DepthTarget
    {
        RenderGraphTexture texture;
        RenderGraphDepthAccess access;
        std::optional<float> clear;
    };

    struct Pass
    {
        std::string name;
        std::vector<Access> accesses;
        std::vector<ColorTarget> colors;
        std::optional<DepthTarget> depth;
        std::function<void(RenderGraphContext&)> execute;
    };

    std::size_t beginPass(std::string name);
    TextureEntry& entry(RenderGraphTexture handle);
    const TextureEntry& entry(RenderGraphTexture handle) const;
    void addAccess(std::size_t pass, RenderGraphTexture texture, RHI::ResourceState state);
    void validate() const;
    [[nodiscard]] bool declares(std::size_t pass, RenderGraphTexture texture) const;

    RenderGraphTexturePool* m_pool;
    std::vector<TextureEntry> m_textures;
    std::vector<Pass> m_passes;
    bool m_executed = false;
};
} // namespace Skyline
