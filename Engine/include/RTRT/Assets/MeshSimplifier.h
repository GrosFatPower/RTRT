#ifndef _RTRT_Assets_MeshSimplifier_
#define _RTRT_Assets_MeshSimplifier_

#include <RTRT/Assets/AssetTypes.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>

#include <cstdint>
#include <string>
#include <vector>

namespace RTRT::Assets
{

// ----------------------------------------------------------------------------
// SimplifyOptions & SimplifyResult
// Controls Quadric Error Metric (QEM) edge-collapse mesh simplification.
// ----------------------------------------------------------------------------
struct SimplifyOptions
{
  float    _TargetRatio     = 0.5f;   // Target triangle ratio in [0.02, 1.0]
  float    _MaxError        = 0.05f;  // Relative to bbox diagonal^2 (<= 0 disables cap)
  float    _BorderWeight    = 100.0f; // Penalty weight for open boundary edges
  float    _UvSeamWeight    = 10.0f;  // Penalty weight for UV / normal seam vertices
  bool     _PreserveNormals = true;   // Reject collapses that flip surviving triangle normals
  uint32_t _MinTriangles    = 4u;     // Hard lower bound on output triangle count
};

struct SimplifyResult
{
  Mesh     _Mesh;
  uint32_t _InputTriangles   = 0u;
  uint32_t _OutputTriangles  = 0u;
  float    _MaxCollapseError = 0.0f;
};

// ----------------------------------------------------------------------------
// MeshSimplifier
// Reusable QEM edge-collapse auto-LOD generator supporting static UV-textured
// meshes and 4-bone skinned meshes, with canonical lod:// URI persistence.
// ----------------------------------------------------------------------------
class MeshSimplifier
{
public:
  static SimplifyResult Simplify( const Mesh & iSrc, const SimplifyOptions & iOptions = {} );

  static std::vector<Core::MeshHandle> GenerateLodChain(
    Registry & ioAssets,
    Core::MeshHandle iBaseMesh,
    const std::vector<float> & iRatios = { 0.5f, 0.25f },
    const SimplifyOptions & iBaseOptions = {} );

  // Canonical URI format: "lod://<BaseMeshKey>?ratio=0.500"
  static std::string MakeLodUri( const std::string & iBaseMeshKey, float iRatio );

  // Resolves a "lod://..." URI from ioAssets (or greybox:// fallback) and registers it.
  static bool TryResolveLodUri( const std::string & iUri,
                                Registry & ioAssets,
                                Core::MeshHandle * oHandle = nullptr );
};

} // namespace RTRT::Assets

#endif /* _RTRT_Assets_MeshSimplifier_ */
