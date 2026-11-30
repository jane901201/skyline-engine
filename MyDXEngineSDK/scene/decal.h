#pragma once

#include "node.h"

namespace Skyline
{
class Decal final : public Node
{
  public:
    Decal(Scene& scene, DecalSettings settings, std::string name = {}, EntityId parent = nullEntity)
        : Node(scene, std::move(name), parent)
    {
        try
        {
            scene.SetDecal(Id(), std::move(settings));
        }
        catch (...)
        {
            scene.DestroyEntity(Id());
            throw;
        }
    }

    void SetSettings(DecalSettings settings) { GetScene().SetDecal(Id(), std::move(settings)); }
    [[nodiscard]] const DecalSettings& Settings() const { return GetScene().GetDecal(Id()); }
    void SetVisible(bool visible) { GetScene().SetDecalVisible(Id(), visible); }
};
}
