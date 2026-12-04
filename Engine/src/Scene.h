#ifndef _Scene_
#define _Scene_

#include "Light.h"
#include "Camera.h"
#include "Material.h"
#include "MeshInstance.h"
#include "Primitive.h"
#include "PrimitiveInstance.h"
#include "Texture.h"
#include "GpuBvh.h"
#include "EnvMap.h"
#include "Animation.h"
#include "WaterSettings.h"
#include <vector>
#include <map>
#include <memory>
#include <array>

namespace RTRT
{

class Texture;
class Mesh;
struct Material;

static constexpr int S_TextureBucketCount = 5;

struct CompiledTextureBucket
{
  int                        _Size = 0;
  std::vector<unsigned char> _Pixels;
  int                        _LayerCount = 0;
};

struct TextureArrayMapping
{
  int _BucketID = -1;
  int _LayerID = -1;
  int _ContentWidth = 0;
  int _ContentHeight = 0;
};

static_assert(sizeof(TextureArrayMapping) == 4 * sizeof(int), "Texture array mapping must match the GLSL ivec4 layout");

class Scene
{
public:
  Scene();
  virtual ~Scene();

  void Clear();

  int AddTexture( const std::string & iFilename, int iNbComponents = 4, TexFormat iFormat = TexFormat::TEX_UNSIGNED_BYTE );
  int AddTexture( const std::string & iTexName, unsigned char * iTexData, int iWidth, int iHeight, int iNbComponents );
  int AddMaterial( Material & ioMaterial, const std::string & iName );

  int AddMesh( Mesh * iMesh );
  int AddMesh( const std::string& iFilename );
  int AddMeshInstance( MeshInstance & iMeshInstance );

  int AddPrimitive( const Primitive & iPrimitive );
  int AddPrimitiveInstance( PrimitiveInstance & iPrimitiveInstance );
  int AddPrimitiveInstance( int iPrimitiveID, int iMaterialID, const Mat4x4 & iTransform );

  bool LoadEnvMap( const std::string & iFilename );
  void ResetEnvMap();

  void SetCamera( const Camera & iCamera ) { _Camera = iCamera; _HasExplicitCamera = true; }
  Camera & GetCamera() { return _Camera; }
  bool HasExplicitCamera() const { return _HasExplicitCamera; }

  void AddLight( const Light & iLight ) { _Lights.push_back(iLight); }
  void RemoveLight( unsigned int iIndex ) { if ( iIndex < _Lights.size() ) _Lights.erase( _Lights.begin() + iIndex ); }
  Light * GetLight( unsigned int iIndex ) { return ( iIndex < _Lights.size() ) ? &_Lights[iIndex] : nullptr; }

  int FindMaterialID( const std::string & iMateralName ) const;
  std::string FindMaterialName( int iMaterialID ) const;

  int FindTextureID( const std::string & iTextureName ) const;
  int FindMeshID( const std::string& iMeshName ) const;

  std::string FindPrimitiveName( int iPrimitiveInstanceID ) const;

  int GetNbLights()             const { return static_cast<int>(_Lights.size());             }
  int GetNbMaterials()          const { return static_cast<int>(_Materials.size());          }
  int GetNbTextures()           const { return static_cast<int>(_Textures.size());           }
  int GetNbMeshes()             const { return static_cast<int>(_Meshes.size());             }
  int GetNbMeshInstances()      const { return static_cast<int>(_MeshInstances.size());      }
  int GetNbPrimitiveInstances() const { return static_cast<int>(_PrimitiveInstances.size()); }

  EnvMap & GetEnvMap() { return _EnvMap; }

  std::vector<MeshInstance>      & GetMeshInstances()      { return _MeshInstances;      }
  std::vector<PrimitiveInstance> & GetPrimitiveInstances() { return _PrimitiveInstances; }
  std::vector<Material>          & GetMaterials()          { return _Materials;          }
  std::vector<Texture*>          & GetTextures()           { return _Textures;           }
  std::vector<Mesh*>             & GetMeshes()             { return _Meshes;             }
  std::vector<Primitive*>        & GetPrimitives()         { return _Primitives;         }

  std::vector<SceneNode>         & GetNodes()              { return _Nodes;              }
  const std::vector<SceneNode>   & GetNodes()        const { return _Nodes;              }
  std::vector<Skin>              & GetSkins()              { return _Skins;              }
  const std::vector<Skin>        & GetSkins()        const { return _Skins;              }
  std::vector<AnimationClip>     & GetAnimations()         { return _Animations;         }
  const std::vector<AnimationClip> & GetAnimations() const { return _Animations;         }
  AnimationState                 & GetAnimationState()     { return _AnimationState;     }
  const AnimationState           & GetAnimationState() const { return _AnimationState;   }
  std::vector<WaterSurface>      & GetWaterSurfaces()      { return _WaterSurfaces;      }
  const std::vector<WaterSurface> & GetWaterSurfaces() const { return _WaterSurfaces;    }

  bool HasAnimations() const { return !_Animations.empty(); }
  bool HasSkinnedMeshes() const;
  void UpdateNodeHierarchyAndSkinning();
  bool EvaluateAnimationAtTime( int iClipIndex, float iTime );
  bool UpdateAnimations( float iDeltaTime );
  bool ResetAnimationsToInitialPose();

  // Compiled data
  void CompileMeshData( Vec2i iTextureArraySize = Vec2i(0), bool iBuildTextureArray = true, bool iBuildBVH = true, bool iUseTextureBuckets = true );
  int RebuildTLASData();
  int RefitBLASData();
  int GetNbFaces() const { return _NbFaces; }
  int GetNbCompiledTex() const { return _NbCompiledTex; }
  const std::vector<Vec3>          & GetVertices()               const { return _Vertices;                }
  const std::vector<Vec3>          & GetNormals()                const { return _Normals;                 }
  const std::vector<Vec3>          & GetUVMatID()                const { return _UVMatID;                 }
  const std::vector<Vec3i>         & GetIndices()                const { return _Indices;                 }
  const std::array<CompiledTextureBucket, S_TextureBucketCount> & GetCompiledTextureBuckets() const { return _CompiledTextureBuckets; }
  const std::vector<TextureArrayMapping> & GetTextureArrayMappings() const { return _TextureArrayMappings; }
  const std::vector<Vec3>          & GetMeshBBoxes()             const { return _MeshBBoxes;              }
  const std::vector<int>           & GetMeshIdxRange()           const { return _MeshIdxRange;            }
  const std::vector<GpuBvh::Node>  & GetTLASNode()               const { return _TLAS._Nodes;             }
  const std::vector<Mat4x4>        & GetTLASPackedTransforms()   const { return _TLASPackedTransforms;    }
  const std::vector<Vec2i>         & GetTLASPackedMeshMatID()    const { return _TLASPackedMeshMatID;     }
  const std::vector<GpuBvh::Node>  & GetBLASNode()               const { return _BLASNodes;               }
  const std::vector<Vec2i>         & GetBLASNodeRange()          const { return _BLASNodesRange;          }
  const std::vector<Vec3i>         & GetBLASPackedIndices()      const { return _BLASPackedIndices;       }
  const std::vector<Vec2i>         & GetBLASPackedIndicesRange() const { return _BLASPackedIndicesRange;  }
  const std::vector<Vec3>          & GetBLASPackedVertices()     const { return _BLASPackedVertices;      }
  const std::vector<Vec3>          & GetBLASPackedNormals()      const { return _BLASPackedNormals;       }
  const std::vector<Vec2>          & GetBLASPackedUVs()          const { return _BLASPackedUVs;           }

private:

  Camera                         _Camera;
  bool                           _HasExplicitCamera = false;
  EnvMap                         _EnvMap;
  std::vector<Light>             _Lights;
  std::vector<Material>          _Materials;
  std::map<std::string,int>      _MaterialIDs;
  std::vector<MeshInstance>      _MeshInstances;
  std::map<std::string,int>      _PrimitiveNames;
  std::vector<PrimitiveInstance> _PrimitiveInstances;

  std::vector<Texture*>          _Textures;
  std::vector<Mesh*>             _Meshes;
  std::vector<Primitive*>        _Primitives;

  // Compiled data
  int                            _NbFaces = 0;
  std::vector<Vec3>              _Vertices;
  std::vector<Vec3>              _Normals;
  std::vector<Vec3>              _UVMatID;
  std::vector<Vec3i>             _Indices;
  int                            _NbCompiledTex = 0;
  std::array<CompiledTextureBucket, S_TextureBucketCount> _CompiledTextureBuckets;
  std::vector<TextureArrayMapping> _TextureArrayMappings;
  std::vector<Vec3>              _MeshBBoxes;
  std::vector<int>               _MeshIdxRange;

  // BVH
  GpuTLAS                        _TLAS;
  std::vector<Mat4x4>            _TLASPackedTransforms;
  std::vector<Vec2i>             _TLASPackedMeshMatID;    // (MeshID, MathID)
  std::vector<GpuBvh::Node>      _BLASNodes;
  std::vector<Vec2i>             _BLASNodesRange;         // (StartIdx, Length)
  std::vector<Vec3i>             _BLASPackedIndices;      // (VertIdx, NormIdx, UVsIdx)
  std::vector<Vec2i>             _BLASPackedIndicesRange; // (StartIdx, Length)
  std::vector<Vec3>              _BLASPackedVertices;
  std::vector<Vec3>              _BLASPackedNormals;
  std::vector<Vec2>              _BLASPackedUVs;
  std::vector<Vec2i>             _BLASVerticesRange;      // (StartIdx, Length)
  std::vector<Vec2i>             _BLASNormalsRange;       // (StartIdx, Length)

  // Hierarchy, Skinning & Animations
  std::vector<SceneNode>         _Nodes;
  std::vector<Skin>              _Skins;
  std::vector<AnimationClip>     _Animations;
  AnimationState                 _AnimationState;

  // Dynamic water surfaces
  std::vector<WaterSurface>      _WaterSurfaces;
};

}

#endif /* _Scene_ */
