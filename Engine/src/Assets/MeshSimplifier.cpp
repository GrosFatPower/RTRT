#include <RTRT/Assets/MeshSimplifier.h>
#include <RTRT/Assets/GreyboxPrimitives.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace RTRT::Assets
{

namespace
{

// ----------------------------------------------------------------------------
// Symmetric 4x4 Quadric Matrix (stored as 10 upper-triangular doubles)
// ----------------------------------------------------------------------------
struct Quadric
{
  double _M[10] = {};

  void Clear() noexcept
  {
    for ( double & v : _M )
      v = 0.0;
  }

  void AddPlane( double iA, double iB, double iC, double iD, double iWeight = 1.0 ) noexcept
  {
    _M[0] += iWeight * iA * iA;
    _M[1] += iWeight * iA * iB;
    _M[2] += iWeight * iA * iC;
    _M[3] += iWeight * iA * iD;
    _M[4] += iWeight * iB * iB;
    _M[5] += iWeight * iB * iC;
    _M[6] += iWeight * iB * iD;
    _M[7] += iWeight * iC * iC;
    _M[8] += iWeight * iC * iD;
    _M[9] += iWeight * iD * iD;
  }

  void Add( const Quadric & iOther ) noexcept
  {
    for ( int i = 0; i < 10; ++i )
      _M[i] += iOther._M[i];
  }

  double Evaluate( const Vec3 & iP ) const noexcept
  {
    const double x = static_cast<double>(iP.x);
    const double y = static_cast<double>(iP.y);
    const double z = static_cast<double>(iP.z);
    return _M[0] * x * x + 2.0 * _M[1] * x * y + 2.0 * _M[2] * x * z + 2.0 * _M[3] * x
         + _M[4] * y * y + 2.0 * _M[5] * y * z + 2.0 * _M[6] * y
         + _M[7] * z * z + 2.0 * _M[8] * z
         + _M[9];
  }

  bool SolveOptimalPosition( Vec3 & oPos ) const noexcept
  {
    const double a00 = _M[0], a01 = _M[1], a02 = _M[2];
    const double a11 = _M[4], a12 = _M[5];
    const double a22 = _M[7];

    const double b0 = -_M[3];
    const double b1 = -_M[6];
    const double b2 = -_M[8];

    const double c00 = a11 * a22 - a12 * a12;
    const double c01 = a02 * a12 - a01 * a22;
    const double c02 = a01 * a12 - a02 * a11;

    const double det = a00 * c00 + a01 * c01 + a02 * c02;
    if ( std::abs(det) < 1e-10 )
      return false;

    const double invDet = 1.0 / det;
    const double c11 = a00 * a22 - a02 * a02;
    const double c12 = a01 * a02 - a00 * a12;
    const double c22 = a00 * a11 - a01 * a01;

    const double x = ( c00 * b0 + c01 * b1 + c02 * b2 ) * invDet;
    const double y = ( c01 * b0 + c11 * b1 + c12 * b2 ) * invDet;
    const double z = ( c02 * b0 + c12 * b1 + c22 * b2 ) * invDet;

    if ( !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) )
      return false;

    oPos = Vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
    return true;
  }
};

struct CornerKey
{
  int _Pos  = -1;
  int _Norm = -1;
  int _Uv   = -1;

  bool operator==( const CornerKey & iOther ) const noexcept
  {
    return ( _Pos == iOther._Pos ) && ( _Norm == iOther._Norm ) && ( _Uv == iOther._Uv );
  }
};

struct CornerKeyHash
{
  size_t operator()( const CornerKey & iK ) const noexcept
  {
    size_t h = static_cast<size_t>(iK._Pos) * 73856093u;
    h ^= static_cast<size_t>(iK._Norm) * 19349663u;
    h ^= static_cast<size_t>(iK._Uv) * 83492791u;
    return h;
  }
};

inline uint64_t PackEdgeKey( uint32_t iA, uint32_t iB ) noexcept
{
  const uint32_t lo = ( iA < iB ) ? iA : iB;
  const uint32_t hi = ( iA < iB ) ? iB : iA;
  return ( static_cast<uint64_t>(lo) << 32u ) | static_cast<uint64_t>(hi);
}

struct WorkingVertex
{
  Vec3                  _Pos      = Vec3(0.0f);
  Vec3                  _Normal   = Vec3(0.0f, 1.0f, 0.0f);
  Vec2                  _Uv       = Vec2(0.0f);
  Vec4i                 _Joints   = Vec4i(0);
  Vec4                  _Weights  = Vec4(0.0f);
  Quadric               _Quadric;
  uint32_t              _Revision = 0u;
  bool                  _Border   = false;
  bool                  _UvSeam   = false;
  bool                  _Removed  = false;
  std::vector<uint32_t> _Tris;
};

struct WorkingTri
{
  uint32_t _V[3]    = { 0u, 0u, 0u };
  Vec3     _Normal  = Vec3(0.0f, 1.0f, 0.0f);
  bool     _Removed = false;
};

struct EdgeCandidate
{
  double   _Error = 0.0;
  uint32_t _V0    = 0u;
  uint32_t _V1    = 0u;
  uint32_t _Rev0  = 0u;
  uint32_t _Rev1  = 0u;
  Vec3     _TargetPos = Vec3(0.0f);
  float    _BlendT    = 0.5f;

  bool operator>( const EdgeCandidate & iOther ) const noexcept
  {
    return _Error > iOther._Error;
  }
};

void MergeSkinWeights( const Vec4i & iJ0,
                       const Vec4 &  iW0,
                       const Vec4i & iJ1,
                       const Vec4 &  iW1,
                       float         iT,
                       Vec4i &       oJoints,
                       Vec4 &        oWeights ) noexcept
{
  const float a = std::clamp(1.0f - iT, 0.0f, 1.0f);
  const float b = std::clamp(iT, 0.0f, 1.0f);

  std::array<std::pair<int, float>, 8> merged;
  int count = 0;

  auto accumulate = [&]( int iJoint, float iWeight )
  {
    if ( ( iJoint < 0 ) || ( iWeight <= 1e-6f ) )
      return;
    for ( int i = 0; i < count; ++i )
    {
      if ( merged[i].first == iJoint )
      {
        merged[i].second += iWeight;
        return;
      }
    }
    if ( count < 8 )
    {
      merged[count] = { iJoint, iWeight };
      ++count;
    }
  };

  for ( int k = 0; k < 4; ++k )
    accumulate(iJ0[k], iW0[k] * a);
  for ( int k = 0; k < 4; ++k )
    accumulate(iJ1[k], iW1[k] * b);

  std::sort(merged.begin(), merged.begin() + count,
    []( const std::pair<int, float> & iLhs, const std::pair<int, float> & iRhs )
    {
      return iLhs.second > iRhs.second;
    });

  oJoints  = Vec4i(0);
  oWeights = Vec4(0.0f);

  const int keep = std::min(count, 4);
  float total = 0.0f;
  for ( int k = 0; k < keep; ++k )
  {
    oJoints[k]  = merged[k].first;
    oWeights[k] = merged[k].second;
    total      += merged[k].second;
  }

  if ( total > 1e-6f )
  {
    const float inv = 1.0f / total;
    for ( int k = 0; k < keep; ++k )
      oWeights[k] *= inv;
  }
  else
  {
    oJoints  = iJ0;
    oWeights = iW0;
  }
}

bool ComputeTriangleNormal( const Vec3 & iP0, const Vec3 & iP1, const Vec3 & iP2, Vec3 & oNormal, float & oArea2 ) noexcept
{
  const Vec3 e1 = iP1 - iP0;
  const Vec3 e2 = iP2 - iP0;
  const Vec3 n  = glm::cross(e1, e2);
  oArea2 = glm::length(n);
  if ( oArea2 <= 1e-10f )
  {
    oNormal = Vec3(0.0f, 1.0f, 0.0f);
    return false;
  }
  oNormal = n / oArea2;
  return true;
}

EdgeCandidate EvaluateEdgeCollapse( uint32_t iV0,
                                    uint32_t iV1,
                                    const std::vector<WorkingVertex> & iVerts,
                                    float iSeamWeight ) noexcept
{
  const WorkingVertex & a = iVerts[iV0];
  const WorkingVertex & b = iVerts[iV1];

  Quadric q = a._Quadric;
  q.Add(b._Quadric);

  const Vec3 p0 = a._Pos;
  const Vec3 p1 = b._Pos;
  const Vec3 pm = 0.5f * ( p0 + p1 );

  Vec3 bestPos = pm;
  double bestErr = q.Evaluate(pm);

  const double e0 = q.Evaluate(p0);
  if ( e0 < bestErr )
  {
    bestErr = e0;
    bestPos = p0;
  }
  const double e1 = q.Evaluate(p1);
  if ( e1 < bestErr )
  {
    bestErr = e1;
    bestPos = p1;
  }

  Vec3 optPos(0.0f);
  if ( !a._Border && !b._Border && !a._UvSeam && !b._UvSeam && q.SolveOptimalPosition(optPos) )
  {
    const float edgeLen = glm::length(p1 - p0);
    const float distToMid = glm::length(optPos - pm);
    if ( distToMid <= std::max(edgeLen * 2.0f, 1e-4f) )
    {
      const double eOpt = q.Evaluate(optPos);
      if ( eOpt < bestErr )
      {
        bestErr = eOpt;
        bestPos = optPos;
      }
    }
  }

  // Softly penalize collapsing across UV seams or borders so seams hold their shape.
  if ( a._UvSeam != b._UvSeam )
    bestErr += static_cast<double>(iSeamWeight) * 1e-3;
  if ( a._Border || b._Border )
    bestErr += static_cast<double>(iSeamWeight) * 1e-2;

  const Vec3 seg = p1 - p0;
  const float segLenSq = glm::dot(seg, seg);
  const float t = ( segLenSq > 1e-10f )
    ? std::clamp(glm::dot(bestPos - p0, seg) / segLenSq, 0.0f, 1.0f)
    : 0.5f;

  EdgeCandidate cand;
  cand._Error     = std::max(0.0, bestErr);
  cand._V0        = iV0;
  cand._V1        = iV1;
  cand._Rev0      = a._Revision;
  cand._Rev1      = b._Revision;
  cand._TargetPos = bestPos;
  cand._BlendT    = t;
  return cand;
}

std::string ExtractBaseKeyFromLodUri( const std::string & iUri, float & oRatio )
{
  const std::string prefix = "lod://";
  oRatio = 0.5f;
  if ( iUri.compare(0u, prefix.size(), prefix) != 0 )
    return {};

  const size_t queryPos = iUri.find("?ratio=", prefix.size());
  if ( queryPos == std::string::npos )
    return {};

  const std::string baseKey = iUri.substr(prefix.size(), queryPos - prefix.size());
  const std::string ratioStr = iUri.substr(queryPos + 7u);
  if ( baseKey.empty() || ratioStr.empty() )
    return {};

  oRatio = std::clamp(static_cast<float>(std::atof(ratioStr.c_str())), 0.02f, 1.0f);
  return baseKey;
}

} // namespace

// ----------------------------------------------------------------------------
// MakeLodUri & TryResolveLodUri
// ----------------------------------------------------------------------------
std::string MeshSimplifier::MakeLodUri( const std::string & iBaseMeshKey, float iRatio )
{
  const float clamped = std::clamp(iRatio, 0.02f, 1.0f);
  char buf[32] = {};
  std::snprintf(buf, sizeof(buf), "%.3f", clamped);
  return "lod://" + iBaseMeshKey + "?ratio=" + std::string(buf);
}

bool MeshSimplifier::TryResolveLodUri( const std::string & iUri,
                                       Registry & ioAssets,
                                       Core::MeshHandle * oHandle )
{
  if ( oHandle )
    *oHandle = Core::MeshHandle::Invalid();

  const Core::MeshHandle existing = ioAssets.FindMesh(iUri);
  if ( existing.IsValid() )
  {
    if ( oHandle )
      *oHandle = existing;
    return true;
  }

  float ratio = 0.5f;
  const std::string baseKey = ExtractBaseKeyFromLodUri(iUri, ratio);
  if ( baseKey.empty() )
    return false;

  Core::MeshHandle baseHandle = ioAssets.FindMesh(baseKey);
  if ( !baseHandle.IsValid() && ( baseKey.compare(0u, 10u, "greybox://") == 0 ) )
  {
    GreyboxPrimitives::TryResolveProceduralUri(baseKey, ioAssets);
    baseHandle = ioAssets.FindMesh(baseKey);
  }
  if ( !baseHandle.IsValid() )
    return false;

  const Mesh * baseMesh = ioAssets.GetMesh(baseHandle);
  if ( !baseMesh || baseMesh->_Indices.empty() )
    return false;

  SimplifyOptions opts;
  opts._TargetRatio = ratio;
  opts._MaxError    = 0.0f; // Ensure URI ratio always reproduces deterministically
  SimplifyResult res = Simplify(*baseMesh, opts);
  res._Mesh._Name       = iUri;
  res._Mesh._SourcePath = iUri;
  res._Mesh._DefaultSkeleton = baseMesh->_DefaultSkeleton;

  const Core::MeshHandle lodHandle = ioAssets.AddMesh(std::move(res._Mesh), iUri);
  if ( oHandle )
    *oHandle = lodHandle;
  return lodHandle.IsValid();
}

// ----------------------------------------------------------------------------
// GenerateLodChain
// ----------------------------------------------------------------------------
std::vector<Core::MeshHandle> MeshSimplifier::GenerateLodChain(
  Registry & ioAssets,
  Core::MeshHandle iBaseMesh,
  const std::vector<float> & iRatios,
  const SimplifyOptions & iBaseOptions )
{
  std::vector<Core::MeshHandle> chain;
  if ( !iBaseMesh.IsValid() )
    return chain;

  const Mesh * baseMesh = ioAssets.GetMesh(iBaseMesh);
  if ( !baseMesh )
    return chain;

  const std::string baseKey = !baseMesh->_SourcePath.empty() ? baseMesh->_SourcePath : baseMesh->_Name;
  const Core::SkeletonHandle defaultSkel = baseMesh->_DefaultSkeleton;

  chain.push_back(iBaseMesh);

  for ( float ratio : iRatios )
  {
    const float clampedRatio = std::clamp(ratio, 0.02f, 0.99f);
    const std::string lodUri = MakeLodUri(baseKey, clampedRatio);
    const Core::MeshHandle existing = ioAssets.FindMesh(lodUri);
    if ( existing.IsValid() )
    {
      chain.push_back(existing);
      continue;
    }

    // Fetch pointer fresh each iteration in case Registry storage grew.
    const Mesh * srcPtr = ioAssets.GetMesh(iBaseMesh);
    if ( !srcPtr )
      break;

    SimplifyOptions opts = iBaseOptions;
    opts._TargetRatio = clampedRatio;
    SimplifyResult res = Simplify(*srcPtr, opts);
    res._Mesh._Name            = lodUri;
    res._Mesh._SourcePath      = lodUri;
    res._Mesh._DefaultSkeleton = defaultSkel;

    const Core::MeshHandle lodHandle = ioAssets.AddMesh(std::move(res._Mesh), lodUri);
    if ( lodHandle.IsValid() )
      chain.push_back(lodHandle);
  }

  return chain;
}

// ----------------------------------------------------------------------------
// Simplify (Quadric Error Metric Edge Collapse)
// ----------------------------------------------------------------------------
SimplifyResult MeshSimplifier::Simplify( const Mesh & iSrc, const SimplifyOptions & iOptions )
{
  SimplifyResult result;
  const uint32_t inputTris = static_cast<uint32_t>(iSrc.TriangleCount());
  result._InputTriangles = inputTris;

  if ( ( inputTris == 0u ) || iSrc._Vertices.empty() )
  {
    result._Mesh = iSrc;
    result._OutputTriangles = inputTris;
    return result;
  }

  const float targetRatio = std::clamp(iOptions._TargetRatio, 0.02f, 1.0f);
  const uint32_t targetTris = std::max(
    std::min(iOptions._MinTriangles, inputTris),
    static_cast<uint32_t>(std::round(static_cast<float>(inputTris) * targetRatio)));

  if ( targetTris >= inputTris )
  {
    result._Mesh = iSrc;
    result._OutputTriangles = inputTris;
    return result;
  }

  const bool hasSkinning = iSrc.HasSkinning();
  const bool hasNormals  = !iSrc._Normals.empty();
  const bool hasUvs      = !iSrc._UVs.empty();

  // Compute bounding box diagonal^2 for relative error threshold.
  AABB<Vec3> bounds;
  for ( const Vec3 & v : iSrc._Vertices )
    bounds.Insert(v);
  const Vec3 extent = bounds._High - bounds._Low;
  const float diagSq = std::max(glm::dot(extent, extent), 1e-6f);
  const double maxAbsError = ( iOptions._MaxError > 0.0f )
    ? ( static_cast<double>(diagSq) * static_cast<double>(iOptions._MaxError) )
    : std::numeric_limits<double>::max();

  // 1. Build deduplicated working vertices from multi-index corners.
  std::vector<WorkingVertex> verts;
  std::vector<WorkingTri>    tris;
  verts.reserve(iSrc._Vertices.size());
  tris.reserve(inputTris);

  std::unordered_map<CornerKey, uint32_t, CornerKeyHash> cornerToVert;
  cornerToVert.reserve(iSrc._Vertices.size() * 2u);
  std::unordered_map<int, uint32_t> posUseCount;

  auto getOrCreateVert = [&]( const Vec3i & iCorner ) -> uint32_t
  {
    const int posIdx  = std::clamp(iCorner.x, 0, static_cast<int>(iSrc._Vertices.size()) - 1);
    const int normIdx = hasNormals ? std::clamp(iCorner.y, 0, static_cast<int>(iSrc._Normals.size()) - 1) : -1;
    const int uvIdx   = hasUvs ? std::clamp(iCorner.z, 0, static_cast<int>(iSrc._UVs.size()) - 1) : -1;

    const CornerKey key{ posIdx, normIdx, uvIdx };
    auto it = cornerToVert.find(key);
    if ( it != cornerToVert.end() )
      return it->second;

    const uint32_t newIdx = static_cast<uint32_t>(verts.size());
    WorkingVertex wv;
    wv._Pos = iSrc._Vertices[static_cast<size_t>(posIdx)];
    if ( normIdx >= 0 )
    {
      const Vec3 n = iSrc._Normals[static_cast<size_t>(normIdx)];
      const float len = glm::length(n);
      wv._Normal = ( len > 1e-6f ) ? ( n / len ) : Vec3(0.0f, 1.0f, 0.0f);
    }
    if ( uvIdx >= 0 )
      wv._Uv = iSrc._UVs[static_cast<size_t>(uvIdx)];
    if ( hasSkinning )
    {
      wv._Joints  = iSrc._Joints[static_cast<size_t>(posIdx)];
      wv._Weights = iSrc._Weights[static_cast<size_t>(posIdx)];
    }

    verts.push_back(std::move(wv));
    cornerToVert.emplace(key, newIdx);
    posUseCount[posIdx] += 1u;
    return newIdx;
  };

  for ( uint32_t t = 0u; t < inputTris; ++t )
  {
    const uint32_t v0 = getOrCreateVert(iSrc._Indices[t * 3u + 0u]);
    const uint32_t v1 = getOrCreateVert(iSrc._Indices[t * 3u + 1u]);
    const uint32_t v2 = getOrCreateVert(iSrc._Indices[t * 3u + 2u]);
    if ( ( v0 == v1 ) || ( v1 == v2 ) || ( v2 == v0 ) )
      continue;

    WorkingTri wt;
    wt._V[0] = v0;
    wt._V[1] = v1;
    wt._V[2] = v2;
    float area2 = 0.0f;
    ComputeTriangleNormal(verts[v0]._Pos, verts[v1]._Pos, verts[v2]._Pos, wt._Normal, area2);
    if ( area2 <= 1e-10f )
      continue;

    const uint32_t triIdx = static_cast<uint32_t>(tris.size());
    tris.push_back(wt);
    verts[v0]._Tris.push_back(triIdx);
    verts[v1]._Tris.push_back(triIdx);
    verts[v2]._Tris.push_back(triIdx);

    // Accumulate face plane quadric on all 3 vertices.
    const double nx = static_cast<double>(wt._Normal.x);
    const double ny = static_cast<double>(wt._Normal.y);
    const double nz = static_cast<double>(wt._Normal.z);
    const double d  = -( nx * static_cast<double>(verts[v0]._Pos.x)
                       + ny * static_cast<double>(verts[v0]._Pos.y)
                       + nz * static_cast<double>(verts[v0]._Pos.z) );
    const double weight = std::max(static_cast<double>(area2) * 0.5, 1e-6);
    verts[v0]._Quadric.AddPlane(nx, ny, nz, d, weight);
    verts[v1]._Quadric.AddPlane(nx, ny, nz, d, weight);
    verts[v2]._Quadric.AddPlane(nx, ny, nz, d, weight);
  }

  // Mark UV/normal seam vertices (shared position with multiple distinct corners).
  for ( const auto & kv : cornerToVert )
  {
    if ( posUseCount[kv.first._Pos] > 1u )
      verts[kv.second]._UvSeam = true;
  }

  // 2. Detect open boundary edges and add perpendicular penalty planes.
  struct EdgeUse
  {
    uint32_t _Count    = 0u;
    uint32_t _FirstTri = 0u;
    uint32_t _V0       = 0u;
    uint32_t _V1       = 0u;
  };
  std::unordered_map<uint64_t, EdgeUse> edgeUses;
  edgeUses.reserve(tris.size() * 2u);

  for ( uint32_t ti = 0u; ti < static_cast<uint32_t>(tris.size()); ++ti )
  {
    const WorkingTri & wt = tris[ti];
    for ( int e = 0; e < 3; ++e )
    {
      const uint32_t a = wt._V[e];
      const uint32_t b = wt._V[( e + 1 ) % 3];
      const uint64_t key = PackEdgeKey(a, b);
      EdgeUse & use = edgeUses[key];
      if ( use._Count == 0u )
      {
        use._FirstTri = ti;
        use._V0       = a;
        use._V1       = b;
      }
      use._Count += 1u;
    }
  }

  for ( const auto & kv : edgeUses )
  {
    const EdgeUse & use = kv.second;
    if ( use._Count == 1u )
    {
      WorkingVertex & va = verts[use._V0];
      WorkingVertex & vb = verts[use._V1];
      va._Border = true;
      vb._Border = true;

      const Vec3 edgeDir = vb._Pos - va._Pos;
      const float edgeLen = glm::length(edgeDir);
      if ( edgeLen > 1e-6f )
      {
        const Vec3 triN = tris[use._FirstTri]._Normal;
        const Vec3 perp = glm::cross(edgeDir / edgeLen, triN);
        const float pLen = glm::length(perp);
        if ( pLen > 1e-6f )
        {
          const Vec3 pn = perp / pLen;
          const double d = -static_cast<double>(glm::dot(pn, va._Pos));
          const double w = static_cast<double>(iOptions._BorderWeight) * static_cast<double>(edgeLen);
          va._Quadric.AddPlane(pn.x, pn.y, pn.z, d, w);
          vb._Quadric.AddPlane(pn.x, pn.y, pn.z, d, w);
        }
      }
    }
  }

  // 3. Seed min-heap with all unique edges.
  std::priority_queue<EdgeCandidate, std::vector<EdgeCandidate>, std::greater<EdgeCandidate>> heap;
  for ( const auto & kv : edgeUses )
    heap.push(EvaluateEdgeCollapse(kv.second._V0, kv.second._V1, verts, iOptions._UvSeamWeight));

  // 4. Iteratively collapse lowest-error edges until target triangle count is reached.
  uint32_t liveTris = static_cast<uint32_t>(tris.size());
  double maxUsedError = 0.0;

  while ( ( liveTris > targetTris ) && !heap.empty() )
  {
    const EdgeCandidate cand = heap.top();
    heap.pop();

    WorkingVertex & v0 = verts[cand._V0];
    WorkingVertex & v1 = verts[cand._V1];
    if ( v0._Removed || v1._Removed )
      continue;
    if ( ( v0._Revision != cand._Rev0 ) || ( v1._Revision != cand._Rev1 ) )
      continue;
    if ( cand._Error > maxAbsError )
      break;

    // Check normal flip rejection on all surviving triangles incident to v0 or v1.
    bool flipDetected = false;
    auto checkIncident = [&]( uint32_t iVertIdx, uint32_t iOtherIdx )
    {
      for ( uint32_t ti : verts[iVertIdx]._Tris )
      {
        const WorkingTri & wt = tris[ti];
        if ( wt._Removed )
          continue;
        const bool hasOther = ( wt._V[0] == iOtherIdx ) || ( wt._V[1] == iOtherIdx ) || ( wt._V[2] == iOtherIdx );
        if ( hasOther )
          continue; // Will be removed by collapse.

        const Vec3 p0 = ( wt._V[0] == iVertIdx ) ? cand._TargetPos : verts[wt._V[0]]._Pos;
        const Vec3 p1 = ( wt._V[1] == iVertIdx ) ? cand._TargetPos : verts[wt._V[1]]._Pos;
        const Vec3 p2 = ( wt._V[2] == iVertIdx ) ? cand._TargetPos : verts[wt._V[2]]._Pos;

        Vec3 newN(0.0f);
        float newArea2 = 0.0f;
        if ( !ComputeTriangleNormal(p0, p1, p2, newN, newArea2) )
        {
          flipDetected = true;
          return;
        }
        if ( iOptions._PreserveNormals && ( glm::dot(wt._Normal, newN) < 0.2f ) )
        {
          flipDetected = true;
          return;
        }
      }
    };

    checkIncident(cand._V0, cand._V1);
    if ( !flipDetected )
      checkIncident(cand._V1, cand._V0);
    if ( flipDetected )
      continue;

    // Commit collapse: merge v1 into v0.
    v0._Pos = cand._TargetPos;
    const Vec3 interpN = glm::mix(v0._Normal, v1._Normal, cand._BlendT);
    const float nLen = glm::length(interpN);
    v0._Normal = ( nLen > 1e-6f ) ? ( interpN / nLen ) : v0._Normal;
    v0._Uv     = glm::mix(v0._Uv, v1._Uv, cand._BlendT);
    if ( hasSkinning )
    {
      Vec4i mergedJ(0);
      Vec4  mergedW(0.0f);
      MergeSkinWeights(v0._Joints, v0._Weights, v1._Joints, v1._Weights, cand._BlendT, mergedJ, mergedW);
      v0._Joints  = mergedJ;
      v0._Weights = mergedW;
    }

    v0._Quadric.Add(v1._Quadric);
    v0._Border = v0._Border || v1._Border;
    v0._UvSeam = v0._UvSeam || v1._UvSeam;
    v0._Revision += 1u;
    v1._Removed = true;

    maxUsedError = std::max(maxUsedError, cand._Error);

    // Update incident triangles of v0 and v1.
    std::vector<uint32_t> mergedTris;
    mergedTris.reserve(v0._Tris.size() + v1._Tris.size());

    std::unordered_set<uint32_t> neighborVerts;
    for ( uint32_t ti : v0._Tris )
    {
      WorkingTri & wt = tris[ti];
      if ( wt._Removed )
        continue;
      if ( ( wt._V[0] == cand._V1 ) || ( wt._V[1] == cand._V1 ) || ( wt._V[2] == cand._V1 ) )
      {
        wt._Removed = true;
        --liveTris;
        continue;
      }
      float area2 = 0.0f;
      ComputeTriangleNormal(verts[wt._V[0]]._Pos, verts[wt._V[1]]._Pos, verts[wt._V[2]]._Pos, wt._Normal, area2);
      mergedTris.push_back(ti);
      for ( int k = 0; k < 3; ++k )
      {
        if ( wt._V[k] != cand._V0 )
          neighborVerts.insert(wt._V[k]);
      }
    }

    for ( uint32_t ti : v1._Tris )
    {
      WorkingTri & wt = tris[ti];
      if ( wt._Removed )
        continue;
      for ( int k = 0; k < 3; ++k )
      {
        if ( wt._V[k] == cand._V1 )
          wt._V[k] = cand._V0;
      }
      if ( ( wt._V[0] == wt._V[1] ) || ( wt._V[1] == wt._V[2] ) || ( wt._V[2] == wt._V[0] ) )
      {
        wt._Removed = true;
        --liveTris;
        continue;
      }
      float area2 = 0.0f;
      ComputeTriangleNormal(verts[wt._V[0]]._Pos, verts[wt._V[1]]._Pos, verts[wt._V[2]]._Pos, wt._Normal, area2);
      mergedTris.push_back(ti);
      for ( int k = 0; k < 3; ++k )
      {
        if ( wt._V[k] != cand._V0 )
          neighborVerts.insert(wt._V[k]);
      }
    }

    v0._Tris = std::move(mergedTris);
    v1._Tris.clear();

    // Push updated edge collapse candidates for all neighbors of v0.
    for ( uint32_t nb : neighborVerts )
    {
      if ( !verts[nb]._Removed )
        heap.push(EvaluateEdgeCollapse(cand._V0, nb, verts, iOptions._UvSeamWeight));
    }
  }

  // 5. Compact surviving vertices & triangles into output Assets::Mesh.
  Mesh outMesh;
  outMesh._Name            = iSrc._Name;
  outMesh._SourcePath      = iSrc._SourcePath;
  outMesh._DefaultSkeleton = iSrc._DefaultSkeleton;

  std::vector<int32_t> remap(verts.size(), -1);
  outMesh._Indices.reserve(liveTris * 3u);

  for ( const WorkingTri & wt : tris )
  {
    if ( wt._Removed )
      continue;

    for ( int k = 0; k < 3; ++k )
    {
      const uint32_t oldIdx = wt._V[k];
      int32_t newIdx = remap[oldIdx];
      if ( newIdx < 0 )
      {
        newIdx = static_cast<int32_t>(outMesh._Vertices.size());
        remap[oldIdx] = newIdx;
        outMesh._Vertices.push_back(verts[oldIdx]._Pos);
        outMesh._Normals.push_back(verts[oldIdx]._Normal);
        outMesh._UVs.push_back(verts[oldIdx]._Uv);
        if ( hasSkinning )
        {
          outMesh._Joints.push_back(verts[oldIdx]._Joints);
          outMesh._Weights.push_back(verts[oldIdx]._Weights);
        }
      }
      outMesh._Indices.emplace_back(newIdx, newIdx, newIdx);
    }
  }

  outMesh.ComputeBounds();

  result._OutputTriangles  = static_cast<uint32_t>(outMesh.TriangleCount());
  result._MaxCollapseError = static_cast<float>(maxUsedError);
  result._Mesh             = std::move(outMesh);
  return result;
}

} // namespace RTRT::Assets
