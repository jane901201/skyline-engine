#pragma once

#include "object.h"
#include "scene.h"

namespace Skyline
{
/// 節點控制代碼不擁有實體；Scene 必須比控制代碼存活更久。
class Node : public Object
{
  public:
    explicit Node(Scene& scene, std::string name = {}, EntityId parent = nullEntity)
        : m_scene(scene), m_id(scene.CreateEntity(std::move(name), parent))
    {
    }

    [[nodiscard]] EntityId Id() const noexcept { return m_id; }
    [[nodiscard]] const std::string& Name() const { return m_scene.Name(m_id); }
    void SetName(std::string name) { m_scene.SetName(m_id, std::move(name)); }
    [[nodiscard]] EntityId Parent() const { return m_scene.Parent(m_id); }
    [[nodiscard]] const std::vector<EntityId>& Children() const { return m_scene.Children(m_id); }
    void SetParent(EntityId parent, bool keepWorldTransform = true)
    {
        m_scene.SetParent(m_id, parent, keepWorldTransform);
    }

    [[nodiscard]] const Transform& LocalTransform() const { return m_scene.LocalTransform(m_id); }
    void SetLocalTransform(const Transform& transform) { m_scene.SetLocalTransform(m_id, transform); }
    [[nodiscard]] Matrix WorldMatrix() const { return m_scene.WorldMatrix(m_id); }

  protected:
    [[nodiscard]] Scene& GetScene() const noexcept { return m_scene; }

  private:
    Scene& m_scene;
    EntityId m_id;
};
}
