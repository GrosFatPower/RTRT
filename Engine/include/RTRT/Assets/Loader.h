#ifndef _RTRT_Assets_Loader_
#define _RTRT_Assets_Loader_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include "RenderSettings.h"

#include <cstdint>
#include <string>
#include <vector>

namespace RTRT::Assets
{

// ----------------------------------------------------------------------------
// ModelPrefab
// Reusable, zero-reparse template imported from .glb / .gltf / .obj files.
// Instantiated in O(nodes) onto any EntityWorld with namespaced registry keys
// so multiple assets sharing clip/texture names never collide.
// ----------------------------------------------------------------------------
struct ModelPrefabPrim
{
  Core::MeshHandle     _Mesh;
  Core::MaterialHandle _Material;
  int                  _SkinIndex = -1;
  std::string          _PrimName;
  bool                 _Visible   = true;
};

struct ModelPrefabNode
{
  std::string                  _Name;
  int                          _ParentIndex = -1;
  Vec3                         _LocalPos    = Vec3(0.0f);
  Vec4                         _LocalRot    = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
  Vec3                         _LocalScale  = Vec3(1.0f);
  std::vector<ModelPrefabPrim> _Prims;
};

struct ModelPrefabSkin
{
  Core::SkeletonHandle _Skeleton;
  std::vector<int>     _JointNodeIndices;
};

struct ModelPrefabClip
{
  std::string          _Name;
  Core::AnimClipHandle _Handle;
  float                _Duration      = 0.0f;
  int                  _RootNodeIndex = 0;
};

struct ModelPrefab
{
  std::string                  _SourcePath;
  std::vector<ModelPrefabNode> _Nodes;
  std::vector<int>             _RootNodeIndices;
  std::vector<ModelPrefabSkin> _Skins;
  std::vector<ModelPrefabClip> _Clips;

  bool IsValid() const noexcept { return !_Nodes.empty(); }

  Core::AnimClipHandle FindClip( const std::string & iName ) const noexcept;
  int                  FindNodeIndex( const std::string & iName ) const noexcept;
};

struct ModelInstantiateDesc
{
  Core::EntityHandle _Parent;
  std::string        _RootName;
  Vec3               _LocalPos                   = Vec3(0.0f);
  Vec4               _LocalRot                   = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
  Vec3               _LocalScale                 = Vec3(1.0f);
  uint32_t           _EntityFlags                = World::EntityFlag_None;
  bool               _Visible                    = true;
  bool               _CastShadow                 = true;
  bool               _ReceivesDecals             = true;
  int                _OnlySubtreeNodeIndex       = -1;
  bool               _ZeroSubtreeRootTranslation = true;
};

struct ModelInstance
{
  Core::EntityHandle              _RootEntity;
  Core::EntityHandle              _AnimatorEntity;
  std::vector<Core::EntityHandle> _NodeEntities;

  Core::EntityHandle FindNodeEntity( const ModelPrefab & iPrefab, const std::string & iNodeName ) const noexcept;
};

// ----------------------------------------------------------------------------
// Loader
// Unified asset & scene loader targeting EntityWorld + Assets::Registry.
// Supports .world.json natively and bridges legacy .scene, .gltf/.glb, .obj.
// ----------------------------------------------------------------------------
class Loader
{
public:
  static bool LoadScene( const std::string & iFilename,
                         World::EntityWorld & oWorld,
                         Registry & ioAssets,
                         RenderSettings & oRenderSettings );

  static Core::TextureHandle LoadTextureFromFile( const std::string & iFilename,
                                                  Registry & ioAssets,
                                                  const std::string & iAssetKey = "" );

  static bool LoadModelPrefab( const std::string & iFilename,
                               Registry & ioAssets,
                               ModelPrefab & oPrefab );

  static ModelInstance InstantiateModelPrefab( const ModelPrefab & iPrefab,
                                               World::EntityWorld & ioWorld,
                                               const Registry & iAssets,
                                               const ModelInstantiateDesc & iDesc = {} );

  static void SetSubtreeVisible( World::EntityWorld & ioWorld,
                                 Core::EntityHandle iRoot,
                                 bool iVisible );
};

} // namespace RTRT::Assets

#endif /* _RTRT_Assets_Loader_ */
