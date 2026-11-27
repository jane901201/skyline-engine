#include "render_graph.h"

#include <stdexcept>

namespace Skyline
{
namespace
{
bool sameTexture(const RenderGraphTextureDesc& left, const RenderGraphTextureDesc& right)
{
    return left.width == right.width && left.height == right.height && left.format == right.format &&
           left.usage == right.usage;
}

// 依用途選擇建立時的初始狀態，之後由 CommandContext 追蹤實際狀態
RHI::ResourceState initialState(RHI::TextureUsage usage)
{
    using RHI::TextureUsage;
    if (hasUsage(usage, TextureUsage::RenderTarget))
        return RHI::ResourceState::RenderTarget;
    if (hasUsage(usage, TextureUsage::DepthStencil))
        return RHI::ResourceState::DepthWrite;
    if (hasUsage(usage, TextureUsage::Sampled))
        return RHI::ResourceState::ShaderRead;
    if (hasUsage(usage, TextureUsage::Storage))
        return RHI::ResourceState::Storage;
    return RHI::ResourceState::Common;
}
} // namespace

std::shared_ptr<RHI::Texture> RenderGraphTexturePool::acquire(const RenderGraphTextureDesc& desc)
{
    for (Entry& entry : m_entries)
    {
        if (!entry.used && sameTexture(entry.desc, desc))
        {
            entry.used = true;
            return entry.texture;
        }
    }

    RHI::TextureDesc textureDesc;
    textureDesc.width = desc.width;
    textureDesc.height = desc.height;
    textureDesc.format = desc.format;
    textureDesc.usage = desc.usage;
    textureDesc.initialState = initialState(desc.usage);
    textureDesc.debugName = desc.name;
    m_entries.push_back({desc, m_device->createTexture(textureDesc), true});
    return m_entries.back().texture;
}

void RenderGraphTexturePool::endFrame()
{
    // 本影格沒有使用的貼圖（例如視窗縮放後的舊尺寸）直接釋放；命令列表仍持有參考直到 GPU 完成
    std::erase_if(m_entries, [](const Entry& entry) { return !entry.used; });
    for (Entry& entry : m_entries)
        entry.used = false;
}

RenderGraphTexture RenderGraphBuilder::createTexture(const RenderGraphTextureDesc& desc)
{
    return m_graph->createTexture(desc);
}

void RenderGraphBuilder::read(RenderGraphTexture texture)
{
    m_graph->addAccess(m_pass, texture, RHI::ResourceState::ShaderRead);
}

void RenderGraphBuilder::readWrite(RenderGraphTexture texture)
{
    m_graph->addAccess(m_pass, texture, RHI::ResourceState::Storage);
}

void RenderGraphBuilder::setColorTarget(RenderGraphTexture texture, std::optional<std::array<float, 4>> clearColor)
{
    const auto& pass = m_graph->m_passes[m_pass];
    if (!pass.colors.empty())
        throw std::logic_error("RenderGraph: Pass '" + pass.name + "' already has a color target.");
    addColorTarget(texture, clearColor);
}

void RenderGraphBuilder::addColorTarget(RenderGraphTexture texture, std::optional<std::array<float, 4>> clearColor)
{
    auto& pass = m_graph->m_passes[m_pass];
    (void)m_graph->entry(texture);
    if (pass.colors.size() == RHI::MaxColorAttachments)
        throw std::logic_error("RenderGraph: Pass '" + pass.name + "' has too many color targets.");
    pass.colors.push_back({texture, clearColor});
}

void RenderGraphBuilder::setDepthTarget(RenderGraphTexture texture, RenderGraphDepthAccess access,
                                        std::optional<float> clearDepth)
{
    auto& pass = m_graph->m_passes[m_pass];
    const auto& target = m_graph->entry(texture);
    if (pass.depth)
        throw std::logic_error("RenderGraph: Pass '" + pass.name + "' already has a depth target.");
    if (target.backBuffer || !hasUsage(target.desc.usage, RHI::TextureUsage::DepthStencil))
        throw std::invalid_argument("RenderGraph: Pass '" + pass.name + "' needs a depth-stencil texture as depth target.");
    if (clearDepth && access != RenderGraphDepthAccess::Write)
        throw std::invalid_argument("RenderGraph: Pass '" + pass.name + "' can only clear a writable depth target.");
    pass.depth = RenderGraph::DepthTarget{texture, access, clearDepth};
}

const std::shared_ptr<RHI::Texture>& RenderGraphContext::texture(RenderGraphTexture handle) const
{
    const auto& entry = m_graph->entry(handle);
    if (entry.backBuffer)
        throw std::logic_error("RenderGraph: The back buffer has no RHI texture object.");
    if (!m_graph->declares(m_pass, handle))
        throw std::logic_error("RenderGraph: Pass '" + m_graph->m_passes[m_pass].name + "' used texture '" +
                               entry.desc.name + "' without declaring it.");
    return entry.texture;
}

RenderGraphTexture RenderGraph::createTexture(const RenderGraphTextureDesc& desc)
{
    if (desc.width == 0 || desc.height == 0)
        throw std::invalid_argument("RenderGraph: Texture '" + desc.name + "' needs a non-zero size.");
    m_textures.push_back({desc, nullptr, true, false, false});
    return {static_cast<std::uint32_t>(m_textures.size() - 1)};
}

RenderGraphTexture RenderGraph::importTexture(std::shared_ptr<RHI::Texture> texture)
{
    if (!texture)
        throw std::invalid_argument("RenderGraph: Imported texture is required.");
    const auto& source = texture->description();
    RenderGraphTextureDesc desc{source.debugName, source.width, source.height, source.format, source.usage};
    m_textures.push_back({std::move(desc), std::move(texture), false, false, true});
    return {static_cast<std::uint32_t>(m_textures.size() - 1)};
}

RenderGraphTexture RenderGraph::importBackBuffer(std::uint32_t width, std::uint32_t height)
{
    if (width == 0 || height == 0)
        throw std::invalid_argument("RenderGraph: Back buffer needs a non-zero size.");
    RenderGraphTextureDesc desc{"Back buffer", width, height, RHI::Format::Unknown, RHI::TextureUsage::RenderTarget};
    // Frame::begin 已清除 Back Buffer，因此視為已有內容
    m_textures.push_back({std::move(desc), nullptr, false, true, true});
    return {static_cast<std::uint32_t>(m_textures.size() - 1)};
}

const RenderGraphTextureDesc& RenderGraph::description(RenderGraphTexture handle) const
{
    return entry(handle).desc;
}

std::size_t RenderGraph::beginPass(std::string name)
{
    if (m_executed)
        throw std::logic_error("RenderGraph: Passes cannot be added after execute().");
    m_passes.push_back({std::move(name), {}, {}, std::nullopt, {}});
    return m_passes.size() - 1;
}

RenderGraph::TextureEntry& RenderGraph::entry(RenderGraphTexture handle)
{
    if (!handle.isValid() || handle.index >= m_textures.size())
        throw std::out_of_range("RenderGraph: Texture handle does not belong to this graph.");
    return m_textures[handle.index];
}

const RenderGraph::TextureEntry& RenderGraph::entry(RenderGraphTexture handle) const
{
    if (!handle.isValid() || handle.index >= m_textures.size())
        throw std::out_of_range("RenderGraph: Texture handle does not belong to this graph.");
    return m_textures[handle.index];
}

void RenderGraph::addAccess(std::size_t pass, RenderGraphTexture texture, RHI::ResourceState state)
{
    const auto& target = entry(texture);
    auto& current = m_passes[pass];
    if (target.backBuffer)
        throw std::invalid_argument("RenderGraph: Pass '" + current.name + "' can only use the back buffer as color target.");
    const auto usage = state == RHI::ResourceState::ShaderRead ? RHI::TextureUsage::Sampled : RHI::TextureUsage::Storage;
    if (!hasUsage(target.desc.usage, usage))
        throw std::invalid_argument("RenderGraph: Pass '" + current.name + "' accesses texture '" + target.desc.name +
                                    "' without the matching usage.");
    for (const Access& access : current.accesses)
        if (access.texture.index == texture.index)
            throw std::logic_error("RenderGraph: Pass '" + current.name + "' declares texture '" + target.desc.name +
                                   "' twice.");
    current.accesses.push_back({texture, state});
}

bool RenderGraph::declares(std::size_t pass, RenderGraphTexture texture) const
{
    const Pass& current = m_passes[pass];
    for (const Access& access : current.accesses)
        if (access.texture.index == texture.index)
            return true;
    for (const auto& color : current.colors)
        if (color.texture.index == texture.index)
            return true;
    return current.depth && current.depth->texture.index == texture.index;
}

void RenderGraph::validate() const
{
    // 依執行順序模擬每張貼圖是否已有內容，在錄製命令前找出讀取未定義資料的 Pass
    std::vector<bool> produced(m_textures.size());
    for (std::size_t index = 0; index < m_textures.size(); ++index)
        produced[index] = m_textures[index].produced;

    for (const Pass& pass : m_passes)
    {
        const auto fail = [&pass](const std::string& message) {
            throw std::logic_error("RenderGraph: Pass '" + pass.name + "' " + message);
        };
        if (!pass.execute)
            fail("has no execute callback.");
        if (pass.depth && pass.colors.empty())
            fail("sets a depth target without a color target.");

        for (const Access& access : pass.accesses)
        {
            const auto& texture = m_textures[access.texture.index];
            for (const auto& color : pass.colors)
                if (color.texture.index == access.texture.index)
                    fail("reads texture '" + texture.desc.name + "' while rendering to it.");
            if (pass.depth && pass.depth->texture.index == access.texture.index)
                fail("reads texture '" + texture.desc.name + "' while rendering to it.");
            if (access.state == RHI::ResourceState::ShaderRead && !produced[access.texture.index])
                fail("reads texture '" + texture.desc.name + "' before any pass writes it.");
        }

        for (std::size_t index = 0; index < pass.colors.size(); ++index)
        {
            const auto& target = pass.colors[index];
            const auto& color = m_textures[target.texture.index];
            const auto& first = m_textures[pass.colors.front().texture.index];
            if (color.backBuffer && (pass.colors.size() != 1 || pass.depth))
                fail("combines the back buffer with other attachments.");
            for (std::size_t previous = 0; previous < index; ++previous)
            {
                const auto previousHandle = pass.colors[previous].texture;
                if (previousHandle.index == target.texture.index ||
                    (color.texture && color.texture == m_textures[previousHandle.index].texture))
                    fail("binds the same color target twice.");
            }
            if (color.desc.width != first.desc.width || color.desc.height != first.desc.height)
                fail("uses color targets of different sizes.");
            if (!color.backBuffer && !hasUsage(color.desc.usage, RHI::TextureUsage::RenderTarget))
                fail("uses texture '" + color.desc.name + "' as color target without RenderTarget usage.");
            if (color.backBuffer && target.clear)
                fail("clears the back buffer; Frame::begin already clears it.");
            if (!target.clear && !produced[target.texture.index])
                fail("loads color target '" + color.desc.name + "' before any pass writes it.");
        }
        if (pass.depth)
        {
            const auto& color = m_textures[pass.colors.front().texture.index];
            const auto& depth = m_textures[pass.depth->texture.index];
            if (depth.desc.width != color.desc.width || depth.desc.height != color.desc.height)
                fail("uses color and depth targets of different sizes.");
            if (!pass.depth->clear && !produced[pass.depth->texture.index])
                fail("uses depth target '" + depth.desc.name + "' before any pass writes it.");
        }

        for (const Access& access : pass.accesses)
            if (access.state == RHI::ResourceState::Storage)
                produced[access.texture.index] = true;
        for (const auto& color : pass.colors)
            produced[color.texture.index] = true;
        if (pass.depth && pass.depth->access == RenderGraphDepthAccess::Write)
            produced[pass.depth->texture.index] = true;
    }
}

void RenderGraph::execute(RHI::CommandContext& commands, std::uint32_t frameIndex)
{
    if (m_executed)
        throw std::logic_error("RenderGraph: A render graph can only execute once.");
    validate();
    m_executed = true;

    // 只為實際被 Pass 使用的暫存貼圖配置資源
    for (std::size_t index = 0; index < m_textures.size(); ++index)
    {
        TextureEntry& texture = m_textures[index];
        if (!texture.transient)
            continue;
        for (std::size_t pass = 0; pass < m_passes.size(); ++pass)
        {
            if (declares(pass, {static_cast<std::uint32_t>(index)}))
            {
                texture.texture = m_pool->acquire(texture.desc);
                break;
            }
        }
    }

    for (std::size_t index = 0; index < m_passes.size(); ++index)
    {
        Pass& pass = m_passes[index];
        for (const Access& access : pass.accesses)
            commands.transition(*m_textures[access.texture.index].texture, access.state);

        if (!pass.colors.empty())
        {
            const TextureEntry& color = m_textures[pass.colors.front().texture.index];
            if (color.backBuffer)
            {
                commands.setBackBufferTarget();
            }
            else
            {
                std::array<const RHI::Texture*, RHI::MaxColorAttachments> targets{};
                for (std::size_t slot = 0; slot < pass.colors.size(); ++slot)
                {
                    targets[slot] = m_textures[pass.colors[slot].texture.index].texture.get();
                    commands.transition(*targets[slot], RHI::ResourceState::RenderTarget);
                }
                const RHI::Texture* depth = nullptr;
                if (pass.depth)
                {
                    depth = m_textures[pass.depth->texture.index].texture.get();
                    commands.transition(*depth, RHI::ResourceState::DepthWrite);
                }
                commands.setRenderTargets(std::span{targets.data(), pass.colors.size()}, depth);
                for (std::size_t slot = 0; slot < pass.colors.size(); ++slot)
                    if (const auto& clear = pass.colors[slot].clear)
                        commands.clearColor(*targets[slot], *clear);
                if (pass.depth && pass.depth->clear)
                    commands.clearDepth(*depth, *pass.depth->clear);
            }

            const auto width = color.desc.width;
            const auto height = color.desc.height;
            commands.setViewport(
                RHI::Viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f},
                RHI::Scissor{0, 0, static_cast<std::int32_t>(width), static_cast<std::int32_t>(height)});
        }

        RenderGraphContext context(commands, frameIndex, *this, index);
        pass.execute(context);
    }

    m_pool->endFrame();
}

std::vector<std::string> RenderGraph::passNames() const
{
    std::vector<std::string> names;
    names.reserve(m_passes.size());
    for (const Pass& pass : m_passes)
        names.push_back(pass.name);
    return names;
}
} // namespace Skyline
