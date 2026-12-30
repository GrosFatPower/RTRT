#ifndef _RTRT_Assets_AssetTypes_
#define _RTRT_Assets_AssetTypes_

#include <RTRT/Core/Handle.h>

#include "MathUtil.h"
#include "Material.h"

#include <cstdint>
#include <string>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace RTRT::Assets
{

// ----------------------------------------------------------------------------
// Mesh (Immutable shared geometry + bind-pose skinning attributes)
// ----------------------------------------------------------------------------
struct Mesh
{
  std::string          _Name;
  std::string          _SourcePath;

  std::vector<Vec3>    _Vertices;
  std::vector<Vec3>    _Normals;
  std::vector<Vec2>    _UVs;
  std::vector<Vec3i>   _Indices;

  // Bind-pose skinning attributes (read-only; posed output lives on SkinInstanceComponent).
  Core::SkeletonHandle _DefaultSkeleton;
  std::vector<Vec4i>   _Joints;
  std::vector<Vec4>    _Weights;

  AABB<Vec3>           _LocalBounds;

  size_t TriangleCount() const noexcept { return _Indices.size() / 3u; }
  bool   HasSkinning()   const noexcept { return !_Joints.empty() && ( _Joints.size() == _Vertices.size() ) && ( _Weights.size() == _Vertices.size() ); }

  void ComputeBounds()
  {
    _LocalBounds = AABB<Vec3>();
    for ( const Vec3 & v : _Vertices )
      _LocalBounds.Insert(v);
  }
};

// ----------------------------------------------------------------------------
// Material (PBR / Disney parameters with typed TextureHandles)
// ----------------------------------------------------------------------------
struct Material
{
  std::string         _Name;

  Vec3                _Albedo           = { 1.0f, 1.0f, 1.0f };
  Vec3                _Emission         = { 0.0f, 0.0f, 0.0f };
  float               _Anisotropic      = 0.0f;

  Vec3                _MediumColor      = { 1.0f, 1.0f, 1.0f };
  float               _MediumAnisotropy = 0.0f;
  MediumType          _MediumType       = MediumType::None;
  float               _MediumDensity    = 0.0f;

  float               _Metallic         = 0.0f;
  float               _Roughness        = 0.5f;
  float               _Subsurface       = 0.0f;
  float               _SpecTint         = 0.0f;

  float               _Sheen            = 0.0f;
  float               _SheenTint        = 0.0f;
  float               _Clearcoat        = 0.0f;
  float               _ClearcoatGloss   = 0.0f;

  float               _SpecTrans        = 0.0f;
  float               _IOR              = 1.5f;

  float               _Opacity          = 1.0f;
  AlphaMode           _AlphaMode        = AlphaMode::Opaque;
  float               _AlphaCutoff      = 0.0f;
  float               _Reflectance      = 0.5f;

  Core::TextureHandle _BaseColorTex;
  Core::TextureHandle _MetallicRoughnessTex;
  Core::TextureHandle _NormalMapTex;
  Core::TextureHandle _EmissionMapTex;

  bool                _UseOrmOcclusion   = false;
  float               _OcclusionStrength = 1.0f;

  MaterialPass ClassifyPass() const noexcept
  {
    if ( AlphaMode::Blend == _AlphaMode )
      return MaterialPass::Blend;
    if ( AlphaMode::Mask == _AlphaMode )
      return MaterialPass::Mask;
    if ( _SpecTrans > MATERIAL_TRANSMISSION_THRESHOLD )
      return MaterialPass::Transmission;
    return MaterialPass::Opaque;
  }
};

// ----------------------------------------------------------------------------
// Texture (API-agnostic CPU image payload)
// ----------------------------------------------------------------------------
struct Texture
{
  std::string          _Name;
  std::string          _SourcePath;
  int                  _Width    = 0;
  int                  _Height   = 0;
  int                  _Channels = 4;
  bool                 _IsFloat  = false;

  std::vector<uint8_t> _PixelsU8;
  std::vector<float>   _PixelsF32;

  bool IsValid() const noexcept
  {
    if ( ( _Width <= 0 ) || ( _Height <= 0 ) || ( _Channels <= 0 ) )
      return false;
    const size_t expected = static_cast<size_t>(_Width) * static_cast<size_t>(_Height) * static_cast<size_t>(_Channels);
    return _IsFloat ? ( _PixelsF32.size() == expected ) : ( _PixelsU8.size() == expected );
  }
};

// ----------------------------------------------------------------------------
// SkeletonSocket & Skeleton (Immutable joint hierarchy + inverse bind matrices + sockets)
// ----------------------------------------------------------------------------
struct SkeletonSocket
{
  std::string _Name;
  std::string _JointName;
  int         _JointIndex = -1;
  Vec3        _LocalPos   = Vec3(0.0f);
  Vec4        _LocalRot   = Vec4(0.0f, 0.0f, 0.0f, 1.0f); // Quaternion (x, y, z, w)
  Vec3        _LocalScale = Vec3(1.0f);

  Mat4x4 ComputeLocalMatrix() const
  {
    const glm::quat q(_LocalRot.w, _LocalRot.x, _LocalRot.y, _LocalRot.z);
    const Mat4x4 t = glm::translate(Mat4x4(1.0f), _LocalPos);
    const Mat4x4 r = glm::mat4_cast(glm::normalize(q));
    const Mat4x4 s = glm::scale(Mat4x4(1.0f), _LocalScale);
    return t * r * s;
  }
};

struct Skeleton
{
  std::string                 _Name;
  std::vector<std::string>    _JointNames;
  std::vector<int>            _JointParents;
  std::vector<Mat4x4>         _InverseBindMatrices;
  std::vector<SkeletonSocket> _Sockets;

  size_t JointCount() const noexcept { return _InverseBindMatrices.size(); }

  int FindJointIndex( const std::string & iJointName ) const noexcept
  {
    if ( iJointName.empty() )
      return -1;
    for ( size_t i = 0u; i < _JointNames.size(); ++i )
    {
      if ( _JointNames[i] == iJointName )
        return static_cast<int>(i);
    }
    return -1;
  }

  const SkeletonSocket * FindSocket( const std::string & iSocketName ) const noexcept
  {
    for ( const SkeletonSocket & s : _Sockets )
    {
      if ( s._Name == iSocketName )
        return &s;
    }
    return nullptr;
  }
};

// ----------------------------------------------------------------------------
// AnimationClip (Immutable keyframe tracks)
// ----------------------------------------------------------------------------
enum class AnimInterpolation
{
  Linear = 0,
  Step,
  CubicSpline
};

enum class AnimTargetPath
{
  Translation = 0,
  Rotation,
  Scale,
  Weights
};

struct AnimSampler
{
  AnimInterpolation  _Interpolation = AnimInterpolation::Linear;
  std::vector<float> _InputTimes;
  std::vector<Vec4>  _OutputValues;
};

struct AnimChannel
{
  int            _SamplerIndex    = -1;
  int            _TargetNodeIndex = -1;
  std::string    _TargetNodeName;
  AnimTargetPath _Path            = AnimTargetPath::Translation;
};

struct AnimEvent
{
  float       _NormalizedTime = 0.0f; // [0.0, 1.0] fraction of clip duration
  std::string _EventName;
};

struct AnimationClip
{
  std::string              _Name;
  float                    _Duration = 0.0f;
  std::vector<AnimSampler> _Samplers;
  std::vector<AnimChannel> _Channels;
  std::vector<AnimEvent>   _Events;
};

// ----------------------------------------------------------------------------
// EnvMap (API-agnostic HDR equirectangular image + importance-sampling CDF)
// ----------------------------------------------------------------------------
struct EnvMap
{
  std::string        _Name;
  std::string        _SourcePath;
  int                _Width       = 0;
  int                _Height      = 0;
  float              _TotalWeight = 0.0f;
  std::vector<float> _RawRGB;
  std::vector<float> _CDF;

  bool IsValid() const noexcept
  {
    return ( _Width > 0 ) && ( _Height > 0 ) && ( _RawRGB.size() == static_cast<size_t>(_Width) * static_cast<size_t>(_Height) * 3u );
  }
};

} // namespace RTRT::Assets

#endif /* _RTRT_Assets_AssetTypes_ */
