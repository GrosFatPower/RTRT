#ifndef _RTRT_World_Components_
#define _RTRT_World_Components_

#include <RTRT/Core/Handle.h>

#include "Light.h"
#include "MathUtil.h"
#include "SkyAtmosphereSettings.h"

#include <cstdint>
#include <string>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace RTRT::World
{

// ----------------------------------------------------------------------------
// EntityFlags
// ----------------------------------------------------------------------------
enum EntityFlags : uint32_t
{
  EntityFlag_None       = 0u,
  EntityFlag_Static     = 1u << 0,
  EntityFlag_EditorOnly = 1u << 1,
  EntityFlag_Transient  = 1u << 2
};

// ----------------------------------------------------------------------------
// TagComponent
// ----------------------------------------------------------------------------
struct TagComponent
{
  std::string _Name;
  uint64_t    _Guid  = 0u;
  uint32_t    _Flags = EntityFlag_None;
};

// ----------------------------------------------------------------------------
// TransformComponent
// Scene graph node transform with intrusive handle-based hierarchy and
// previous-frame world matrix for motion vectors / temporal denoising.
// ----------------------------------------------------------------------------
struct TransformComponent
{
  Vec3               _LocalPos        = Vec3(0.0f);
  Vec4               _LocalRot        = Vec4(0.0f, 0.0f, 0.0f, 1.0f); // Quaternion (x, y, z, w)
  Vec3               _LocalScale      = Vec3(1.0f);

  Vec3               _PrevLocalPos    = Vec3(0.0f);
  Vec4               _PrevLocalRot    = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
  Vec3               _PrevLocalScale  = Vec3(1.0f);
  bool               _HasPrevLocal    = false;

  Core::EntityHandle _Parent;
  Core::EntityHandle _FirstChild;
  Core::EntityHandle _NextSibling;

  Mat4x4             _WorldMatrix     = Mat4x4(1.0f);
  Mat4x4             _PrevWorldMatrix = Mat4x4(1.0f);
  bool               _Dirty           = true;

  Mat4x4 ComputeLocalMatrix() const
  {
    const glm::quat q(_LocalRot.w, _LocalRot.x, _LocalRot.y, _LocalRot.z);
    const Mat4x4 t = glm::translate(Mat4x4(1.0f), _LocalPos);
    const Mat4x4 r = glm::mat4_cast(glm::normalize(q));
    const Mat4x4 s = glm::scale(Mat4x4(1.0f), _LocalScale);
    return t * r * s;
  }

  Mat4x4 ComputeInterpolatedLocalMatrix( float iAlpha ) const
  {
    if ( !_HasPrevLocal || ( iAlpha >= 0.9999f ) )
      return ComputeLocalMatrix();

    const float alpha = ( iAlpha <= 0.0f ) ? 0.0f : iAlpha;
    const Vec3 pos    = glm::mix(_PrevLocalPos, _LocalPos, alpha);
    const Vec3 scale  = glm::mix(_PrevLocalScale, _LocalScale, alpha);
    const glm::quat q0 = glm::normalize(glm::quat(_PrevLocalRot.w, _PrevLocalRot.x, _PrevLocalRot.y, _PrevLocalRot.z));
    const glm::quat q1 = glm::normalize(glm::quat(_LocalRot.w, _LocalRot.x, _LocalRot.y, _LocalRot.z));
    const glm::quat qr = glm::normalize(glm::slerp(q0, q1, alpha));

    const Mat4x4 t = glm::translate(Mat4x4(1.0f), pos);
    const Mat4x4 r = glm::mat4_cast(qr);
    const Mat4x4 s = glm::scale(Mat4x4(1.0f), scale);
    return t * r * s;
  }
};

// ----------------------------------------------------------------------------
// RenderableComponent
// ----------------------------------------------------------------------------
struct RenderableComponent
{
  Core::MeshHandle     _Mesh;
  Core::MaterialHandle _Material;
  bool                 _Visible        = true;
  bool                 _CastShadow     = true;
  bool                 _ReceivesDecals = true;
  uint32_t             _RayTraceMask   = 0xFFu;
  uint32_t             _LayerMask      = 0xFFFFFFFFu;
};

// ----------------------------------------------------------------------------
// SkinInstanceComponent
// Per-entity skinning state; keeps Assets::Mesh bind-pose geometry immutable.
// ----------------------------------------------------------------------------
struct SkinInstanceComponent
{
  Core::SkeletonHandle            _Skeleton;
  std::vector<Core::EntityHandle> _JointEntities;
  std::vector<Mat4x4>             _JointMatrices;
  std::vector<Vec3>               _PosedVertices;
  std::vector<Vec3>               _PosedNormals;
  Core::MeshHandle                _PosedMesh;   // mesh (active LOD) the CPU posed buffers were evaluated from
  bool                            _SkinningDirty        = true;
  bool                            _CpuVerticesDirty     = true;
  bool                            _SkipGpuSkinThisFrame = false;
};

// ----------------------------------------------------------------------------
// AnimatorComponent & AnimEventOccurrence
// Per-entity animation playback & crossfade state.
// ----------------------------------------------------------------------------
struct AnimTargetRestPose
{
  Vec3 _LocalPos   = Vec3(0.0f);
  Vec4 _LocalRot   = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
  Vec3 _LocalScale = Vec3(1.0f);
};

struct AnimEventOccurrence
{
  Core::EntityHandle   _Entity;
  Core::AnimClipHandle _Clip;
  std::string          _EventName;
  float                _NormalizedTime = 0.0f;
};

struct AnimationLodSettings
{
  float _FullRateMaxDist = 25.0f; // 0..25m: 60 Hz (every frame)
  float _HalfRateMaxDist = 55.0f; // 25..55m: 30 Hz (every 2nd frame); >55m or off-frustum: 15 Hz (every 4th frame)
  bool  _SkipOffFrustumGpuSkinning = true;
};

struct AnimationLodStats
{
  uint32_t _ActiveAnimators     = 0u;
  uint32_t _Tier60HzCount       = 0u;
  uint32_t _Tier30HzCount       = 0u;
  uint32_t _Tier15HzCount       = 0u;
  uint32_t _OffFrustumCount     = 0u;
  uint32_t _EvaluatedThisFrame  = 0u;
  uint32_t _SkippedGpuSkinCount = 0u;
};

struct AnimatorComponent
{
  Core::AnimClipHandle            _Clip;
  std::vector<Core::EntityHandle> _TargetEntities;
  std::vector<AnimTargetRestPose> _TargetRestPoses;
  float                           _Time          = 0.0f;
  float                           _Speed         = 1.0f;
  bool                            _Playing       = false;
  bool                            _Loop          = true;
  bool                            _Finished      = false;

  // Active crossfade source state
  Core::AnimClipHandle            _PrevClip;
  float                           _PrevTime      = 0.0f;
  float                           _PrevSpeed     = 1.0f;
  bool                            _PrevLoop      = true;
  float                           _BlendDuration = 0.0f;
  float                           _BlendElapsed  = 0.0f;

  // Internal LOD accumulator
  uint32_t                        _LastPoseEvalFrame = 0u;
  uint8_t                         _LastEvalPeriod    = 1u;
  uint8_t                         _MinPoseEvalPeriod = 1u; // Runtime visual LOD limit (1, 2 or 4 frames)
  bool                            _LastInFrustum     = true;

  bool IsCrossfading() const noexcept
  {
    return _PrevClip.IsValid() && ( _BlendDuration > 1e-5f ) && ( _BlendElapsed < _BlendDuration );
  }

  void CrossfadeTo( Core::AnimClipHandle iNewClip,
                    float iBlendSeconds,
                    bool iLoop = true,
                    float iSpeed = 1.0f ) noexcept
  {
    if ( !iNewClip.IsValid() )
      return;

    if ( _Clip.IsValid() && ( _Clip != iNewClip ) && ( iBlendSeconds > 1e-4f ) )
    {
      _PrevClip      = _Clip;
      _PrevTime      = _Time;
      _PrevSpeed     = _Speed;
      _PrevLoop      = _Loop;
      _BlendDuration = iBlendSeconds;
      _BlendElapsed  = 0.0f;
    }
    else if ( _Clip != iNewClip )
    {
      _PrevClip      = Core::AnimClipHandle::Invalid();
      _BlendDuration = 0.0f;
      _BlendElapsed  = 0.0f;
    }

    _Clip     = iNewClip;
    _Time     = 0.0f;
    _Speed    = iSpeed;
    _Loop     = iLoop;
    _Playing  = true;
    _Finished = false;
  }
};

// ----------------------------------------------------------------------------
// LightComponent
// Position / orientation come from the entity's TransformComponent.
// ----------------------------------------------------------------------------
struct LightComponent
{
  LightType _Type         = LightType::SphereLight;
  Vec3      _Emission     = Vec3(1.0f);
  Vec3      _DirU         = Vec3(1.0f, 0.0f, 0.0f);
  Vec3      _DirV         = Vec3(0.0f, 0.0f, 1.0f);
  float     _Intensity    = 1.0f;
  float     _Radius       = 1.0f;
  float     _ShadowRadius = 0.0f;
  float     _Area         = 4.0f * static_cast<float>(M_PI);
  bool      _CastShadow   = true;
};

// ----------------------------------------------------------------------------
// CameraComponent
// ----------------------------------------------------------------------------
struct CameraComponent
{
  float  _FovY          = 60.0f;
  float  _Near          = 0.1f;
  float  _Far           = 200.0f;
  float  _OrbitDistance = 0.0f;
  bool   _Orthographic  = false;
  float  _OrthoHeight   = 10.0f;
  bool   _Active        = false;
  Mat4x4 _PrevViewProj  = Mat4x4(1.0f);
};

// ----------------------------------------------------------------------------
// TerrainComponent
// ----------------------------------------------------------------------------
struct TerrainComponent
{
  Core::TextureHandle               _HeightmapTex;
  Vec2                              _WorldSize      = Vec2(64.0f, 64.0f);
  float                             _MaxHeight      = 12.0f;
  Vec2i                             _GridResolution = Vec2i(65, 65);
  std::vector<Core::MaterialHandle> _SplatMaterials;
};

// ----------------------------------------------------------------------------
// WaterSurfaceComponent
// ----------------------------------------------------------------------------
struct WaterSurfaceComponent
{
  Vec3               _ShallowColor   = Vec3(0.14f, 0.48f, 0.52f);
  Vec3               _DeepColor      = Vec3(0.02f, 0.10f, 0.18f);
  Vec3               _Absorption     = Vec3(0.45f, 0.12f, 0.08f);
  float              _Roughness      = 0.06f;
  float              _IOR            = 1.333f;
  float              _PatchSize0     = 64.0f;
  float              _PatchSize1     = 17.28f;
  float              _Time           = 0.0f;
  Core::EntityHandle _BoundTerrainEntity;
};

// ----------------------------------------------------------------------------
// SkyAtmosphereComponent
// ----------------------------------------------------------------------------
struct SkyAtmosphereComponent
{
  SkyAtmosphereSettings _Settings;
};

// ----------------------------------------------------------------------------
// GreyboxShapeType & GreyboxBrushComponent
// Parametric blockout geometry serialized via greybox:// URIs & custom pools.
// ----------------------------------------------------------------------------
enum class GreyboxShapeType : uint8_t
{
  Box = 0,
  Ramp,
  Stairs,
  Cylinder,
  Arch,
  Sphere
};

struct GreyboxBrushComponent
{
  GreyboxShapeType _Shape             = GreyboxShapeType::Box;
  Vec3             _Dimensions        = Vec3(2.0f, 2.0f, 2.0f); // (Width X, Height Y, Depth Z)
  uint32_t         _StepCount         = 8u;                     // Stairs
  uint32_t         _Sides             = 24u;                    // Cylinder / Arch
  float            _ArchOpeningWidth  = 1.4f;                   // Arch
  float            _ArchOpeningHeight = 1.8f;                   // Arch
  Vec3             _GridColor         = Vec3(0.48f, 0.50f, 0.53f);
  float            _SubGridMeters     = 1.0f;
  float            _MajorGridMeters   = 5.0f;
  bool             _AutoCollider      = true;
};

// ----------------------------------------------------------------------------
// ParticleEmitterComponent
// Declarative ECS particle emitter bound to a named or .vfx.json preset.
// ----------------------------------------------------------------------------
struct ParticleEmitterComponent
{
  std::string _PresetName;
  std::string _PresetPath;
  bool        _Enabled         = true;
  bool        _Loop            = true;
  float       _EmitRateScale   = 1.0f;
  float       _EmitAccumulator = 0.0f;
  bool        _BurstFired      = false;
};

// ----------------------------------------------------------------------------
// LodGroupComponent
// Distance-based geometry LOD selector with hysteresis and forced editor preview.
// ----------------------------------------------------------------------------
struct LodGroupComponent
{
  static constexpr uint32_t kMaxLevels = 4u;

  Core::MeshHandle _Meshes[kMaxLevels];
  std::string      _MeshUris[kMaxLevels];
  float            _MaxDistances[kMaxLevels] = { 15.0f, 35.0f, 70.0f, 150.0f };
  uint32_t         _LevelCount               = 0u;
  float            _MaxDrawDistance          = 0.0f; // 0 = no distance culling
  int32_t          _ForcedLevel              = -1;   // -1 = automatic
  uint32_t         _ActiveLevel              = 0u;
  bool             _DistanceCulled           = false;
};

} // namespace RTRT::World

#endif /* _RTRT_World_Components_ */
