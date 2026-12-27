#ifndef _Hal_EditorInspectors_
#define _Hal_EditorInspectors_

#include <RTRT/Framework/Editor/SceneEditor.h>
#include <RTRT/Render/DebugDrawPass.h>
#include <RTRT/World/EntityWorld.h>

namespace Hal
{

// ----------------------------------------------------------------------------
// HalEditorInspectors
// Registers Humorless Hal custom component drawers into Framework::SceneEditor
// and emits 3D gizmos into Render::DebugDrawPass (no-ops when RTRT_SHIPPING=1).
// ----------------------------------------------------------------------------
void RegisterHalSceneEditorInspectors( RTRT::Framework::SceneEditor & ioEditor );

void EmitHalDebugGizmos( const RTRT::World::EntityWorld & iWorld,
                         RTRT::Render::DebugDrawPass & ioDebugDraw,
                         int32_t iNextCheckpointIdx = -1,
                         bool iLapActive = false );

} // namespace Hal

#endif /* _Hal_EditorInspectors_ */
