#ifndef _RTRT_Framework_AnimationEditorPanel_
#define _RTRT_Framework_AnimationEditorPanel_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include "MathUtil.h"

#include <string>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// AnimationEditorPanel
// Skeleton joint tree, clip timeline scrubber, A -> B crossfade previewer,
// ImGuizmo 3D Bone Socket placement, AnimEvent authoring, and .animmeta.json
// sidecar persistence.
// ----------------------------------------------------------------------------
class AnimationEditorPanel
{
public:
  AnimationEditorPanel() = default;
  ~AnimationEditorPanel() = default;

  bool Draw( bool & ioOpen,
             World::EntityWorld & ioWorld,
             Assets::Registry & ioAssets,
             Core::EntityHandle iSelectedEntity );

  bool DrawSocketGizmo( World::EntityWorld & ioWorld,
                        Assets::Registry & ioAssets,
                        Core::EntityHandle iSelectedEntity,
                        const Mat4x4 & iViewMatrix,
                        const Mat4x4 & iProjMatrix,
                        const Vec2 & iViewportPos,
                        const Vec2 & iViewportSize );

  void SetEnableSocketGizmo( bool iEnable ) noexcept { _EnableSocketGizmo = iEnable; }
  bool IsSocketGizmoEnabled() const noexcept { return _EnableSocketGizmo; }

private:
  int         _SelectedJointIdx   = -1;
  int         _SelectedSocketIdx  = -1;
  int         _CrossfadeClipIdx   = 0;
  float       _CrossfadeDuration  = 0.25f;
  float       _NewEventNormTime   = 0.5f;
  std::string _NewSocketName      = "Muzzle";
  std::string _NewEventName       = "Footstep";
  std::string _MetaFilePath       = "Assets/Models/character.animmeta.json";
  std::string _StatusMessage;
  bool        _EnableSocketGizmo  = false;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_AnimationEditorPanel_ */
