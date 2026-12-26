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
  bool                            _SkinningDirty = true;
};

// ----------------------------------------------------------------------------
// AnimatorComponent
// Per-entity animation playback state (replaces global Scene::_AnimationState).
// ----------------------------------------------------------------------------
struct AnimatorComponent
{
  Core::AnimClipHandle            _Clip;
  std::vector<Core::EntityHandle> _TargetEntities;
  float                           _Time    = 0.0f;
  float                           _Speed   = 1.0f;
  bool                            _Playing = false;
  bool                            _Loop    = true;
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
  Arch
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

} // namespace RTRT::World

#endif /* _RTRT_World_Components_ */
