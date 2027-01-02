#ifndef _RTRT_Render_FramePacket_
#define _RTRT_Render_FramePacket_

#include <RTRT/Core/Handle.h>

#include "Light.h"
#include "MathUtil.h"

#include <cstdint>
#include <vector>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// InstanceDelta
// Per-entity renderable payload emitted by Render::Extractor.
// ----------------------------------------------------------------------------
struct InstanceDelta
{
  Core::EntityHandle   _Entity;
  Core::MeshHandle     _Mesh;
  Core::MaterialHandle _Material;
  Mat4x4               _WorldMatrix     = Mat4x4(1.0f);
  Mat4x4               _PrevWorldMatrix = Mat4x4(1.0f);
  bool                 _Visible              = true;
  bool                 _CastShadow           = true;
  bool                 _ReceivesDecals       = true;
  uint32_t             _RayTraceMask         = 0xFFu;
  uint32_t             _LayerMask            = 0xFFFFFFFFu;
  bool                 _HasSkinnedPose       = false;
  bool                 _SkipGpuSkinThisFrame = false;
  bool                 _ViewModelFill        = false;
};

// ----------------------------------------------------------------------------
// LightSnapshot
// ----------------------------------------------------------------------------
struct LightSnapshot
{
  Core::EntityHandle _Entity;
  Vec3               _Position     = Vec3(0.0f);
  LightType          _Type         = LightType::SphereLight;
  Vec3               _Emission     = Vec3(1.0f);
  Vec3               _DirU         = Vec3(1.0f, 0.0f, 0.0f);
  Vec3               _DirV         = Vec3(0.0f, 0.0f, 1.0f);
  float              _Intensity    = 1.0f;
  float              _Radius       = 1.0f;
  float              _ShadowRadius = 0.0f;
  float              _Area         = 4.0f * static_cast<float>(M_PI);
  bool               _CastShadow   = true;
};

// ----------------------------------------------------------------------------
// CameraSnapshot
// ----------------------------------------------------------------------------
struct CameraSnapshot
{
  Core::EntityHandle _Entity;
  Mat4x4             _WorldMatrix  = Mat4x4(1.0f);
  Mat4x4             _PrevViewProj = Mat4x4(1.0f);
  float              _FovY         = 60.0f;
  float              _Near         = 0.1f;
  float              _Far          = 200.0f;
  bool               _Orthographic = false;
  float              _OrthoHeight  = 10.0f;
  bool               _Valid        = false;
};

// ----------------------------------------------------------------------------
// FramePacket
// Backend-agnostic delta frame state consumed by GpuScene, SoftwareRasterizer,
// or the Phase 1 Legacy Scene adapter.
// ----------------------------------------------------------------------------
struct FramePacket
{
  float                               _MotionDeltaSeconds = 0.0f;
  Vec3                                _MotionViewer = Vec3(0.0f);
  float                               _MotionRange = 0.0f; // Zero tracks all distances.
  float                               _MotionHysteresis = 0.0f;
  bool                                _CompactVelocity = false;
  uint64_t                            _FrameIndex = 0u;

  std::vector<InstanceDelta>          _UpdatedInstances;
  std::vector<Core::EntityHandle>     _RemovedInstances;

  std::vector<LightSnapshot>          _Lights;
  bool                                _LightsDirty = false;

  CameraSnapshot                      _Camera;

  std::vector<Core::MeshHandle>       _DirtyMeshes;
  std::vector<Core::MeshHandle>       _RemovedMeshes;
  std::vector<Core::MaterialHandle>   _DirtyMaterials;
  std::vector<Core::MaterialHandle>   _RemovedMaterials;
  std::vector<Core::TextureHandle>    _DirtyTextures;
  std::vector<Core::TextureHandle>    _RemovedTextures;
  std::vector<Core::EnvMapHandle>     _DirtyEnvMaps;

  void Clear()
  {
    _UpdatedInstances.clear();
    _RemovedInstances.clear();
    _Lights.clear();
    _LightsDirty = false;
    _Camera      = CameraSnapshot{};
    _DirtyMeshes.clear();
    _RemovedMeshes.clear();
    _DirtyMaterials.clear();
    _RemovedMaterials.clear();
    _DirtyTextures.clear();
    _RemovedTextures.clear();
    _DirtyEnvMaps.clear();
  }

  bool HasGeometryOrInstanceChanges() const noexcept
  {
    return !_UpdatedInstances.empty() || !_RemovedInstances.empty() || !_DirtyMeshes.empty() || !_RemovedMeshes.empty();
  }

  bool HasMaterialOrTextureChanges() const noexcept
  {
    return !_DirtyMaterials.empty() || !_RemovedMaterials.empty() || !_DirtyTextures.empty() || !_RemovedTextures.empty();
  }
};

} // namespace RTRT::Render

#endif /* _RTRT_Render_FramePacket_ */
