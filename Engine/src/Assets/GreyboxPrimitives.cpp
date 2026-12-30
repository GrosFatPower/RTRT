#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Physics/PhysicsComponents.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>

namespace RTRT::Assets::GreyboxPrimitives
{

namespace
{

constexpr float kPi = 3.14159265358979323846f;

bool StartsWith( const std::string & iStr, const char * iPrefix )
{
  const size_t n = std::strlen(iPrefix);
  return ( iStr.size() >= n ) && ( iStr.compare(0u, n, iPrefix) == 0 );
}

std::unordered_map<std::string, std::string> ParseQueryParams( const std::string & iUri )
{
  std::unordered_map<std::string, std::string> params;
  const size_t qPos = iUri.find('?');
  if ( qPos == std::string::npos )
    return params;

  size_t pos = qPos + 1u;
  while ( pos < iUri.size() )
  {
    const size_t amp = iUri.find('&', pos);
    const std::string token = ( amp == std::string::npos ) ? iUri.substr(pos) : iUri.substr(pos, amp - pos);
    const size_t eq = token.find('=');
    if ( eq != std::string::npos )
      params[token.substr(0u, eq)] = token.substr(eq + 1u);
    if ( amp == std::string::npos )
      break;
    pos = amp + 1u;
  }
  return params;
}

float ParamFloat( const std::unordered_map<std::string, std::string> & iParams, const char * iKey, float iDefault )
{
  auto it = iParams.find(iKey);
  if ( it == iParams.end() || it->second.empty() )
    return iDefault;
  return std::strtof(it->second.c_str(), nullptr);
}

uint32_t ParamUInt( const std::unordered_map<std::string, std::string> & iParams, const char * iKey, uint32_t iDefault )
{
  auto it = iParams.find(iKey);
  if ( it == iParams.end() || it->second.empty() )
    return iDefault;
  const unsigned long v = std::strtoul(it->second.c_str(), nullptr, 10);
  return static_cast<uint32_t>(v);
}

// Computes orthonormal surface tangent basis so 1 UV unit == 1.0 meter with zero slope foreshortening.
Vec2 ProjectMetricUV( const Vec3 & iPos, const Vec3 & iNormal )
{
  const Vec3 n = glm::normalize(iNormal);
  const Vec3 refAxis = ( std::fabs(n.y) > 0.98f ) ? Vec3(0.0f, 0.0f, 1.0f) : Vec3(0.0f, 1.0f, 0.0f);
  const Vec3 tangentU = glm::normalize(glm::cross(refAxis, n));
  const Vec3 tangentV = glm::normalize(glm::cross(n, tangentU));
  return Vec2(glm::dot(iPos, tangentU), glm::dot(iPos, tangentV));
}

// Appends one outward-facing CCW triangle using RTRT's 3 Vec3i(vIdx, nIdx, uvIdx) entries/triangle layout.
void AppendMetricTriangle( Mesh & ioMesh,
                           const Vec3 & iP0,
                           const Vec3 & iP1,
                           const Vec3 & iP2,
                           const Vec3 & iOutwardNormal )
{
  const Vec3 n = glm::normalize(iOutwardNormal);
  Vec3 p1 = iP1;
  Vec3 p2 = iP2;
  if ( glm::dot(glm::cross(p1 - iP0, p2 - iP0), n) < 0.0f )
    std::swap(p1, p2);

  const int baseV  = static_cast<int>(ioMesh._Vertices.size());
  const int baseN  = static_cast<int>(ioMesh._Normals.size());
  const int baseUv = static_cast<int>(ioMesh._UVs.size());

  ioMesh._Vertices.push_back(iP0);
  ioMesh._Vertices.push_back(p1);
  ioMesh._Vertices.push_back(p2);

  ioMesh._Normals.push_back(n);
  ioMesh._Normals.push_back(n);
  ioMesh._Normals.push_back(n);

  ioMesh._UVs.push_back(ProjectMetricUV(iP0, n));
  ioMesh._UVs.push_back(ProjectMetricUV(p1, n));
  ioMesh._UVs.push_back(ProjectMetricUV(p2, n));

  ioMesh._Indices.push_back(Vec3i(baseV + 0, baseN + 0, baseUv + 0));
  ioMesh._Indices.push_back(Vec3i(baseV + 1, baseN + 1, baseUv + 1));
  ioMesh._Indices.push_back(Vec3i(baseV + 2, baseN + 2, baseUv + 2));
}

void AppendMetricQuad( Mesh & ioMesh,
                       const Vec3 & iP0,
                       const Vec3 & iP1,
                       const Vec3 & iP2,
                       const Vec3 & iP3,
                       const Vec3 & iOutwardNormal )
{
  AppendMetricTriangle(ioMesh, iP0, iP1, iP2, iOutwardNormal);
  AppendMetricTriangle(ioMesh, iP0, iP2, iP3, iOutwardNormal);
}

uint8_t FloatToByteSrgb( float iLinear )
{
  const float c = std::clamp(iLinear, 0.0f, 1.0f);
  return static_cast<uint8_t>(std::clamp(std::round(c * 255.0f), 0.0f, 255.0f));
}

} // namespace

// ----------------------------------------------------------------------------
// Canonical URI Builders
// ----------------------------------------------------------------------------
std::string MakeBoxUri( const Vec3 & iSize )
{
  char buf[160];
  std::snprintf(buf, sizeof(buf), "greybox://box?w=%.4f&h=%.4f&d=%.4f",
                std::max(0.02f, iSize.x), std::max(0.02f, iSize.y), std::max(0.02f, iSize.z));
  return std::string(buf);
}

std::string MakeRampUri( float iWidth, float iHeight, float iDepth )
{
  char buf[160];
  std::snprintf(buf, sizeof(buf), "greybox://ramp?w=%.4f&h=%.4f&d=%.4f",
                std::max(0.02f, iWidth), std::max(0.02f, iHeight), std::max(0.02f, iDepth));
  return std::string(buf);
}

std::string MakeStairsUri( float iWidth, float iHeight, float iDepth, uint32_t iSteps )
{
  char buf[180];
  std::snprintf(buf, sizeof(buf), "greybox://stairs?w=%.4f&h=%.4f&d=%.4f&steps=%u",
                std::max(0.02f, iWidth), std::max(0.02f, iHeight), std::max(0.02f, iDepth), std::max(1u, iSteps));
  return std::string(buf);
}

std::string MakeCylinderUri( float iRadius, float iHeight, uint32_t iSides )
{
  char buf[160];
  std::snprintf(buf, sizeof(buf), "greybox://cylinder?r=%.4f&h=%.4f&sides=%u",
                std::max(0.02f, iRadius), std::max(0.02f, iHeight), std::clamp(iSides, 6u, 128u));
  return std::string(buf);
}

std::string MakeArchUri( float iWidth,
                         float iHeight,
                         float iDepth,
                         float iOpeningWidth,
                         float iOpeningHeight,
                         uint32_t iSides )
{
  char buf[220];
  std::snprintf(buf, sizeof(buf), "greybox://arch?w=%.4f&h=%.4f&d=%.4f&ow=%.4f&oh=%.4f&sides=%u",
                std::max(0.4f, iWidth),
                std::max(0.4f, iHeight),
                std::max(0.05f, iDepth),
                std::max(0.2f, iOpeningWidth),
                std::max(0.2f, iOpeningHeight),
                std::clamp(iSides, 4u, 64u));
  return std::string(buf);
}

std::string MakeSphereUri( float iRadius,
                           uint32_t iSlices,
                           uint32_t iStacks,
                           const Vec2 & iUvScale )
{
  char buf[200];
  std::snprintf(buf, sizeof(buf), "greybox://sphere?r=%.4f&slices=%u&stacks=%u&su=%.4f&sv=%.4f",
                std::max(0.02f, iRadius),
                std::clamp(iSlices, 8u, 256u),
                std::clamp(iStacks, 4u, 128u),
                std::max(0.05f, iUvScale.x),
                std::max(0.05f, iUvScale.y));
  return std::string(buf);
}

std::string MakeMetricGridTexUri( const Vec3 & iBaseColor, float iSubGridM, float iMajorGridM )
{
  char buf[200];
  std::snprintf(buf, sizeof(buf), "greybox://grid_tex?r=%.3f&g=%.3f&b=%.3f&sub=%.3f&maj=%.3f",
                std::clamp(iBaseColor.x, 0.0f, 1.0f),
                std::clamp(iBaseColor.y, 0.0f, 1.0f),
                std::clamp(iBaseColor.z, 0.0f, 1.0f),
                std::max(0.1f, iSubGridM),
                std::max(0.5f, iMajorGridM));
  return std::string(buf);
}

std::string MakeMetricGridMatUri( const Vec3 & iBaseColor, float iSubGridM, float iMajorGridM )
{
  char buf[200];
  std::snprintf(buf, sizeof(buf), "greybox://grid_mat?r=%.3f&g=%.3f&b=%.3f&sub=%.3f&maj=%.3f",
                std::clamp(iBaseColor.x, 0.0f, 1.0f),
                std::clamp(iBaseColor.y, 0.0f, 1.0f),
                std::clamp(iBaseColor.z, 0.0f, 1.0f),
                std::max(0.1f, iSubGridM),
                std::max(0.5f, iMajorGridM));
  return std::string(buf);
}

// ----------------------------------------------------------------------------
// Box
// ----------------------------------------------------------------------------
Core::MeshHandle GetOrCreateBox( Registry & ioAssets, const Vec3 & iSize )
{
  const float w   = std::max(0.02f, iSize.x);
  const float h   = std::max(0.02f, iSize.y);
  const float d   = std::max(0.02f, iSize.z);
  const std::string uri = MakeBoxUri(Vec3(w, h, d));
  if ( const Core::MeshHandle existing = ioAssets.FindMesh(uri); existing.IsValid() )
    return existing;

  const float hx = 0.5f * w;
  const float hy = 0.5f * h;
  const float hz = 0.5f * d;

  Mesh mesh;
  mesh._Name       = uri;
  mesh._SourcePath = uri;
  mesh._Vertices.reserve(36u);
  mesh._Normals.reserve(36u);
  mesh._UVs.reserve(36u);
  mesh._Indices.reserve(36u);

  // +X, -X
  AppendMetricQuad(mesh, Vec3( hx, -hy,  hz), Vec3( hx, -hy, -hz), Vec3( hx,  hy, -hz), Vec3( hx,  hy,  hz), Vec3( 1.0f, 0.0f, 0.0f));
  AppendMetricQuad(mesh, Vec3(-hx, -hy, -hz), Vec3(-hx, -hy,  hz), Vec3(-hx,  hy,  hz), Vec3(-hx,  hy, -hz), Vec3(-1.0f, 0.0f, 0.0f));
  // +Y, -Y
  AppendMetricQuad(mesh, Vec3(-hx,  hy,  hz), Vec3( hx,  hy,  hz), Vec3( hx,  hy, -hz), Vec3(-hx,  hy, -hz), Vec3(0.0f,  1.0f, 0.0f));
  AppendMetricQuad(mesh, Vec3(-hx, -hy, -hz), Vec3( hx, -hy, -hz), Vec3( hx, -hy,  hz), Vec3(-hx, -hy,  hz), Vec3(0.0f, -1.0f, 0.0f));
  // +Z, -Z
  AppendMetricQuad(mesh, Vec3(-hx, -hy,  hz), Vec3( hx, -hy,  hz), Vec3( hx,  hy,  hz), Vec3(-hx,  hy,  hz), Vec3(0.0f, 0.0f,  1.0f));
  AppendMetricQuad(mesh, Vec3( hx, -hy, -hz), Vec3(-hx, -hy, -hz), Vec3(-hx,  hy, -hz), Vec3( hx,  hy, -hz), Vec3(0.0f, 0.0f, -1.0f));

  mesh.ComputeBounds();
  return ioAssets.AddMesh(std::move(mesh), uri);
}

// ----------------------------------------------------------------------------
// Ramp (rises along +Z from y = -h/2 at z = -d/2 up to y = +h/2 at z = +d/2)
// ----------------------------------------------------------------------------
Core::MeshHandle GetOrCreateRamp( Registry & ioAssets, float iWidth, float iHeight, float iDepth )
{
  const float w = std::max(0.02f, iWidth);
  const float h = std::max(0.02f, iHeight);
  const float d = std::max(0.02f, iDepth);
  const std::string uri = MakeRampUri(w, h, d);
  if ( const Core::MeshHandle existing = ioAssets.FindMesh(uri); existing.IsValid() )
    return existing;

  const float hx = 0.5f * w;
  const float hy = 0.5f * h;
  const float hz = 0.5f * d;

  Mesh mesh;
  mesh._Name       = uri;
  mesh._SourcePath = uri;

  const Vec3 blf(-hx, -hy, -hz);
  const Vec3 brf( hx, -hy, -hz);
  const Vec3 blb(-hx, -hy,  hz);
  const Vec3 brb( hx, -hy,  hz);
  const Vec3 tlb(-hx,  hy,  hz);
  const Vec3 trb( hx,  hy,  hz);

  // Sloped top normal: perpendicular to (+Z*d + +Y*h) pointing up and toward -Z
  const Vec3 slopeNormal = glm::normalize(Vec3(0.0f, d, -h));

  // Bottom (-Y), Back (+Z), Sloped top, Left (-X), Right (+X)
  AppendMetricQuad(mesh, blf, brf, brb, blb, Vec3(0.0f, -1.0f, 0.0f));
  AppendMetricQuad(mesh, blb, brb, trb, tlb, Vec3(0.0f,  0.0f, 1.0f));
  AppendMetricQuad(mesh, blf, brf, trb, tlb, slopeNormal);
  AppendMetricTriangle(mesh, blf, blb, tlb, Vec3(-1.0f, 0.0f, 0.0f));
  AppendMetricTriangle(mesh, brf, trb, brb, Vec3( 1.0f, 0.0f, 0.0f));

  mesh.ComputeBounds();
  return ioAssets.AddMesh(std::move(mesh), uri);
}

// ----------------------------------------------------------------------------
// Stairs (watertight stepped manifold rising along +Z)
// ----------------------------------------------------------------------------
Core::MeshHandle GetOrCreateStairs( Registry & ioAssets, float iWidth, float iHeight, float iDepth, uint32_t iSteps )
{
  const float w        = std::max(0.02f, iWidth);
  const float h        = std::max(0.02f, iHeight);
  const float d        = std::max(0.02f, iDepth);
  const uint32_t steps = std::clamp(iSteps, 1u, 128u);
  const std::string uri = MakeStairsUri(w, h, d, steps);
  if ( const Core::MeshHandle existing = ioAssets.FindMesh(uri); existing.IsValid() )
    return existing;

  const float hx    = 0.5f * w;
  const float hy    = 0.5f * h;
  const float hz    = 0.5f * d;
  const float stepH = h / static_cast<float>(steps);
  const float stepD = d / static_cast<float>(steps);

  Mesh mesh;
  mesh._Name       = uri;
  mesh._SourcePath = uri;

  // Bottom (-Y) & Back (+Z)
  AppendMetricQuad(mesh, Vec3(-hx, -hy, -hz), Vec3(hx, -hy, -hz), Vec3(hx, -hy, hz), Vec3(-hx, -hy, hz), Vec3(0.0f, -1.0f, 0.0f));
  AppendMetricQuad(mesh, Vec3(-hx, -hy,  hz), Vec3(hx, -hy,  hz), Vec3(hx,  hy, hz), Vec3(-hx,  hy, hz), Vec3(0.0f,  0.0f, 1.0f));

  for ( uint32_t s = 0u; s < steps; ++s )
  {
    const float z0 = -hz + static_cast<float>(s) * stepD;
    const float z1 = -hz + static_cast<float>(s + 1u) * stepD;
    const float y0 = -hy + static_cast<float>(s) * stepH;
    const float y1 = -hy + static_cast<float>(s + 1u) * stepH;

    // Riser (-Z) at z0 from y0 -> y1
    AppendMetricQuad(mesh, Vec3(-hx, y0, z0), Vec3(hx, y0, z0), Vec3(hx, y1, z0), Vec3(-hx, y1, z0), Vec3(0.0f, 0.0f, -1.0f));
    // Tread (+Y) at y1 from z0 -> z1
    AppendMetricQuad(mesh, Vec3(-hx, y1, z0), Vec3(hx, y1, z0), Vec3(hx, y1, z1), Vec3(-hx, y1, z1), Vec3(0.0f, 1.0f, 0.0f));
    // Solid side column from floor (-hy) up to y1 across [z0, z1] on -X and +X
    AppendMetricQuad(mesh, Vec3(-hx, -hy, z0), Vec3(-hx, -hy, z1), Vec3(-hx, y1, z1), Vec3(-hx, y1, z0), Vec3(-1.0f, 0.0f, 0.0f));
    AppendMetricQuad(mesh, Vec3( hx, -hy, z1), Vec3( hx, -hy, z0), Vec3( hx, y1, z0), Vec3( hx, y1, z1), Vec3( 1.0f, 0.0f, 0.0f));
  }

  mesh.ComputeBounds();
  return ioAssets.AddMesh(std::move(mesh), uri);
}

// ----------------------------------------------------------------------------
// Cylinder
// ----------------------------------------------------------------------------
Core::MeshHandle GetOrCreateCylinder( Registry & ioAssets, float iRadius, float iHeight, uint32_t iSides )
{
  const float r        = std::max(0.02f, iRadius);
  const float h        = std::max(0.02f, iHeight);
  const uint32_t sides = std::clamp(iSides, 6u, 128u);
  const std::string uri = MakeCylinderUri(r, h, sides);
  if ( const Core::MeshHandle existing = ioAssets.FindMesh(uri); existing.IsValid() )
    return existing;

  const float hy = 0.5f * h;

  Mesh mesh;
  mesh._Name       = uri;
  mesh._SourcePath = uri;

  for ( uint32_t i = 0u; i < sides; ++i )
  {
    const float a0 = ( 2.0f * kPi * static_cast<float>(i) ) / static_cast<float>(sides);
    const float a1 = ( 2.0f * kPi * static_cast<float>(i + 1u) ) / static_cast<float>(sides);

    const float c0 = std::cos(a0);
    const float s0 = std::sin(a0);
    const float c1 = std::cos(a1);
    const float s1 = std::sin(a1);

    const Vec3 b0(r * c0, -hy, r * s0);
    const Vec3 b1(r * c1, -hy, r * s1);
    const Vec3 t0(r * c0,  hy, r * s0);
    const Vec3 t1(r * c1,  hy, r * s1);

    const Vec3 sideNormal = glm::normalize(Vec3(c0 + c1, 0.0f, s0 + s1));
    AppendMetricQuad(mesh, b0, b1, t1, t0, sideNormal);
    AppendMetricTriangle(mesh, Vec3(0.0f,  hy, 0.0f), t0, t1, Vec3(0.0f,  1.0f, 0.0f));
    AppendMetricTriangle(mesh, Vec3(0.0f, -hy, 0.0f), b1, b0, Vec3(0.0f, -1.0f, 0.0f));
  }

  mesh.ComputeBounds();
  return ioAssets.AddMesh(std::move(mesh), uri);
}

// ----------------------------------------------------------------------------
// Arch (watertight monumental doorway/colonnade arch open along Z)
// ----------------------------------------------------------------------------
Core::MeshHandle GetOrCreateArch( Registry & ioAssets,
                                  float iWidth,
                                  float iHeight,
                                  float iDepth,
                                  float iOpeningWidth,
                                  float iOpeningHeight,
                                  uint32_t iSides )
{
  const float w        = std::max(0.4f, iWidth);
  const float h        = std::max(0.4f, iHeight);
  const float d        = std::max(0.05f, iDepth);
  const float openW    = std::clamp(iOpeningWidth, 0.2f, w - 0.16f);
  const float openH    = std::clamp(iOpeningHeight, 0.2f, h - 0.08f);
  const uint32_t sides = std::clamp(iSides, 4u, 64u);
  const std::string uri = MakeArchUri(w, h, d, openW, openH, sides);
  if ( const Core::MeshHandle existing = ioAssets.FindMesh(uri); existing.IsValid() )
    return existing;

  const float hx    = 0.5f * w;
  const float hy    = 0.5f * h;
  const float hz    = 0.5f * d;
  const float archR = std::min(0.5f * openW, openH);
  const float jambTopY = -hy + ( openH - archR );

  Mesh mesh;
  mesh._Name       = uri;
  mesh._SourcePath = uri;

  // Outer left (-X), right (+X), top (+Y), and left/right pier bottom soles (-Y)
  AppendMetricQuad(mesh, Vec3(-hx, -hy, -hz), Vec3(-hx, -hy,  hz), Vec3(-hx,  hy,  hz), Vec3(-hx,  hy, -hz), Vec3(-1.0f, 0.0f, 0.0f));
  AppendMetricQuad(mesh, Vec3( hx, -hy,  hz), Vec3( hx, -hy, -hz), Vec3( hx,  hy, -hz), Vec3( hx,  hy,  hz), Vec3( 1.0f, 0.0f, 0.0f));
  AppendMetricQuad(mesh, Vec3(-hx,  hy,  hz), Vec3( hx,  hy,  hz), Vec3( hx,  hy, -hz), Vec3(-hx,  hy, -hz), Vec3( 0.0f, 1.0f, 0.0f));
  AppendMetricQuad(mesh, Vec3(-hx, -hy, -hz), Vec3(-archR, -hy, -hz), Vec3(-archR, -hy, hz), Vec3(-hx, -hy, hz), Vec3(0.0f, -1.0f, 0.0f));
  AppendMetricQuad(mesh, Vec3(archR, -hy, -hz), Vec3(hx, -hy, -hz), Vec3(hx, -hy, hz), Vec3(archR, -hy, hz), Vec3(0.0f, -1.0f, 0.0f));

  // Straight lower pier walls below springline (jambTopY > -hy)
  if ( jambTopY > -hy + 1e-4f )
  {
    // Inner jamb tunnel walls
    AppendMetricQuad(mesh, Vec3(-archR, -hy,  hz), Vec3(-archR, -hy, -hz), Vec3(-archR, jambTopY, -hz), Vec3(-archR, jambTopY,  hz), Vec3( 1.0f, 0.0f, 0.0f));
    AppendMetricQuad(mesh, Vec3( archR, -hy, -hz), Vec3( archR, -hy,  hz), Vec3( archR, jambTopY,  hz), Vec3( archR, jambTopY, -hz), Vec3(-1.0f, 0.0f, 0.0f));

    // Front (+Z) & Back (-Z) lower piers
    AppendMetricQuad(mesh, Vec3(-hx, -hy,  hz), Vec3(-archR, -hy,  hz), Vec3(-archR, jambTopY,  hz), Vec3(-hx, jambTopY,  hz), Vec3(0.0f, 0.0f,  1.0f));
    AppendMetricQuad(mesh, Vec3(archR, -hy, hz), Vec3(hx, -hy, hz), Vec3(hx, jambTopY, hz), Vec3(archR, jambTopY, hz), Vec3(0.0f, 0.0f, 1.0f));
    AppendMetricQuad(mesh, Vec3(-archR, -hy, -hz), Vec3(-hx, -hy, -hz), Vec3(-hx, jambTopY, -hz), Vec3(-archR, jambTopY, -hz), Vec3(0.0f, 0.0f, -1.0f));
    AppendMetricQuad(mesh, Vec3(hx, -hy, -hz), Vec3(archR, -hy, -hz), Vec3(archR, jambTopY, -hz), Vec3(hx, jambTopY, -hz), Vec3(0.0f, 0.0f, -1.0f));
  }

  // Semicircular arch voussoirs from angle pi (left: x = -archR) -> 0 (right: x = +archR)
  const uint32_t halfSides = std::max(2u, sides / 2u);
  const uint32_t totalSegs = halfSides * 2u;
  for ( uint32_t i = 0u; i < totalSegs; ++i )
  {
    const float a0 = kPi * ( 1.0f - static_cast<float>(i) / static_cast<float>(totalSegs) );
    const float a1 = kPi * ( 1.0f - static_cast<float>(i + 1u) / static_cast<float>(totalSegs) );

    const Vec2 in0(archR * std::cos(a0), jambTopY + archR * std::sin(a0));
    const Vec2 in1(archR * std::cos(a1), jambTopY + archR * std::sin(a1));

    // Project ray from arch center (0, jambTopY) onto outer U-frame [-hx..hx] x [jambTopY..hy]
    auto projectOuter = [&]( float iAngle ) -> Vec2
    {
      const float dx = std::cos(iAngle);
      const float dy = std::sin(iAngle);
      float t = 1e6f;
      if ( std::fabs(dx) > 1e-5f )
        t = std::min(t, hx / std::fabs(dx));
      if ( dy > 1e-5f )
        t = std::min(t, ( hy - jambTopY ) / dy);
      return Vec2(dx * t, jambTopY + std::max(0.0f, dy * t));
    };

    const Vec2 out0 = projectOuter(a0);
    const Vec2 out1 = projectOuter(a1);

    // Inner curved ceiling (normal points inward toward arch center)
    const float midA = 0.5f * ( a0 + a1 );
    const Vec3 inwardN = glm::normalize(Vec3(-std::cos(midA), -std::sin(midA), 0.0f));
    AppendMetricQuad(mesh,
                     Vec3(in0.x, in0.y,  hz),
                     Vec3(in0.x, in0.y, -hz),
                     Vec3(in1.x, in1.y, -hz),
                     Vec3(in1.x, in1.y,  hz),
                     inwardN);

    // Front (+Z) & Back (-Z) spandrel wedges
    AppendMetricQuad(mesh,
                     Vec3(in0.x,  in0.y,  hz),
                     Vec3(in1.x,  in1.y,  hz),
                     Vec3(out1.x, out1.y, hz),
                     Vec3(out0.x, out0.y, hz),
                     Vec3(0.0f, 0.0f, 1.0f));
    AppendMetricQuad(mesh,
                     Vec3(in1.x,  in1.y,  -hz),
                     Vec3(in0.x,  in0.y,  -hz),
                     Vec3(out0.x, out0.y, -hz),
                     Vec3(out1.x, out1.y, -hz),
                     Vec3(0.0f, 0.0f, -1.0f));

    // Close upper outer corners if one segment transitions across (-hx, hy) or (+hx, hy)
    if ( ( out0.x < -hx + 1e-4f ) && ( out1.y > hy - 1e-4f ) )
    {
      const Vec2 cornerL(-hx, hy);
      if ( ( glm::length(out0 - cornerL) > 1e-4f ) && ( glm::length(out1 - cornerL) > 1e-4f ) )
      {
        AppendMetricTriangle(mesh, Vec3(out0.x, out0.y,  hz), Vec3(out1.x, out1.y,  hz), Vec3(cornerL.x, cornerL.y,  hz), Vec3(0.0f, 0.0f,  1.0f));
        AppendMetricTriangle(mesh, Vec3(out1.x, out1.y, -hz), Vec3(out0.x, out0.y, -hz), Vec3(cornerL.x, cornerL.y, -hz), Vec3(0.0f, 0.0f, -1.0f));
      }
    }
    if ( ( out0.y > hy - 1e-4f ) && ( out1.x > hx - 1e-4f ) )
    {
      const Vec2 cornerR(hx, hy);
      if ( ( glm::length(out0 - cornerR) > 1e-4f ) && ( glm::length(out1 - cornerR) > 1e-4f ) )
      {
        AppendMetricTriangle(mesh, Vec3(out0.x, out0.y,  hz), Vec3(out1.x, out1.y,  hz), Vec3(cornerR.x, cornerR.y,  hz), Vec3(0.0f, 0.0f,  1.0f));
        AppendMetricTriangle(mesh, Vec3(out1.x, out1.y, -hz), Vec3(out0.x, out0.y, -hz), Vec3(cornerR.x, cornerR.y, -hz), Vec3(0.0f, 0.0f, -1.0f));
      }
    }
  }

  mesh.ComputeBounds();
  return ioAssets.AddMesh(std::move(mesh), uri);
}

// ----------------------------------------------------------------------------
// Sphere (smooth analytical normals + configurable equirectangular UV tiling)
// ----------------------------------------------------------------------------
Core::MeshHandle GetOrCreateSphere( Registry & ioAssets,
                                    float iRadius,
                                    uint32_t iSlices,
                                    uint32_t iStacks,
                                    const Vec2 & iUvScale )
{
  const float    r      = std::max(0.02f, iRadius);
  const uint32_t slices = std::clamp(iSlices, 8u, 256u);
  const uint32_t stacks = std::clamp(iStacks, 4u, 128u);
  const Vec2     uvS(std::max(0.05f, iUvScale.x), std::max(0.05f, iUvScale.y));

  const std::string uri = MakeSphereUri(r, slices, stacks, uvS);
  if ( const Core::MeshHandle existing = ioAssets.FindMesh(uri); existing.IsValid() )
    return existing;

  Mesh mesh;
  mesh._Name       = uri;
  mesh._SourcePath = uri;

  const uint32_t stride    = slices + 1u;
  const uint32_t vertCount = ( stacks + 1u ) * stride;
  mesh._Vertices.reserve(vertCount);
  mesh._Normals.reserve(vertCount);
  mesh._UVs.reserve(vertCount);

  for ( uint32_t st = 0u; st <= stacks; ++st )
  {
    const float vFrac = static_cast<float>(st) / static_cast<float>(stacks);
    const float theta = kPi * vFrac;
    const float sinT  = std::sin(theta);
    const float cosT  = std::cos(theta);

    for ( uint32_t sl = 0u; sl <= slices; ++sl )
    {
      const float uFrac = static_cast<float>(sl) / static_cast<float>(slices);
      const float phi   = 2.0f * kPi * uFrac;

      Vec3 n(sinT * std::cos(phi), cosT, sinT * std::sin(phi));
      const float nLen = glm::length(n);
      if ( nLen > 1e-6f )
        n /= nLen;
      else
        n = Vec3(0.0f, ( cosT >= 0.0f ) ? 1.0f : -1.0f, 0.0f);

      mesh._Vertices.push_back(n * r);
      mesh._Normals.push_back(n);
      mesh._UVs.push_back(Vec2(uFrac * uvS.x, vFrac * uvS.y));
    }
  }

  auto emitTri = [&]( uint32_t iA, uint32_t iB, uint32_t iC )
  {
    const Vec3 pA = mesh._Vertices[iA];
    const Vec3 pB = mesh._Vertices[iB];
    const Vec3 pC = mesh._Vertices[iC];
    const Vec3 crossN = glm::cross(pB - pA, pC - pA);
    const Vec3 avgN   = mesh._Normals[iA] + mesh._Normals[iB] + mesh._Normals[iC];
    if ( glm::dot(crossN, crossN) < 1e-12f )
      return;

    uint32_t b = iB;
    uint32_t c = iC;
    if ( glm::dot(crossN, avgN) < 0.0f )
      std::swap(b, c);

    const int ia = static_cast<int>(iA);
    const int ib = static_cast<int>(b);
    const int ic = static_cast<int>(c);
    mesh._Indices.push_back(Vec3i(ia, ia, ia));
    mesh._Indices.push_back(Vec3i(ib, ib, ib));
    mesh._Indices.push_back(Vec3i(ic, ic, ic));
  };

  mesh._Indices.reserve(static_cast<size_t>(stacks) * static_cast<size_t>(slices) * 6u);
  for ( uint32_t st = 0u; st < stacks; ++st )
  {
    for ( uint32_t sl = 0u; sl < slices; ++sl )
    {
      const uint32_t i00 = st * stride + sl;
      const uint32_t i01 = i00 + 1u;
      const uint32_t i10 = ( st + 1u ) * stride + sl;
      const uint32_t i11 = i10 + 1u;

      if ( st > 0u )
        emitTri(i00, i01, i11);
      if ( st < ( stacks - 1u ) )
        emitTri(i00, i11, i10);
    }
  }

  mesh.ComputeBounds();
  return ioAssets.AddMesh(std::move(mesh), uri);
}

// ----------------------------------------------------------------------------
// Metric Grid Texture & Material
// One texture tile spans iMajorGridM meters (default 5m x 5m = 5x5 sub-squares of 1m).
// wait: since projectMetricUV emits 1 UV = 1.0 meter, a 1m x 1m repeating tile with
// crisp 1m border + 0.25m sub-ticks tiles seamlessly across arbitrary world coordinates!
// ----------------------------------------------------------------------------
Core::TextureHandle GetOrCreateMetricGridTexture( Registry & ioAssets,
                                                  const Vec3 & iBaseColor,
                                                  float iSubGridM,
                                                  float iMajorGridM )
{
  const std::string uri = MakeMetricGridTexUri(iBaseColor, iSubGridM, iMajorGridM);
  if ( const Core::TextureHandle existing = ioAssets.FindTexture(uri); existing.IsValid() )
    return existing;

  constexpr int kRes = 256;
  Texture tex;
  tex._Name       = uri;
  tex._SourcePath = uri;
  tex._Width      = kRes;
  tex._Height     = kRes;
  tex._Channels   = 4;
  tex._IsFloat    = false;
  tex._PixelsU8.resize(static_cast<size_t>(kRes) * kRes * 4u);

  const Vec3 baseCol = glm::clamp(iBaseColor, Vec3(0.05f), Vec3(0.98f));
  const int subDivs  = std::clamp(static_cast<int>(std::round(1.0f / std::clamp(iSubGridM, 0.1f, 2.0f))), 1, 10);

  for ( int y = 0; y < kRes; ++y )
  {
    for ( int x = 0; x < kRes; ++x )
    {
      const bool checkerHalf = ( ( ( x * 2 ) / kRes ) ^ ( ( y * 2 ) / kRes ) ) != 0;
      Vec3 col = baseCol * ( checkerHalf ? 0.94f : 1.04f );

      // Fine sub-division lines inside the 1.0 m tile
      if ( subDivs > 1 )
      {
        const int subPeriod = std::max(8, kRes / subDivs);
        if ( ( ( x % subPeriod ) < 1 ) || ( ( y % subPeriod ) < 1 ) )
          col *= 0.80f;
      }

      // Crisp 1.0 m primary metric border line
      const bool majorEdge = ( x < 3 ) || ( x >= kRes - 2 ) || ( y < 3 ) || ( y >= kRes - 2 );
      const bool halfEdge  = ( std::abs(x - kRes / 2) <= 1 ) || ( std::abs(y - kRes / 2) <= 1 );
      if ( majorEdge )
        col = glm::mix(col, Vec3(0.96f), 0.62f);
      else if ( halfEdge )
        col *= 0.78f;

      const size_t idx = ( static_cast<size_t>(y) * kRes + static_cast<size_t>(x) ) * 4u;
      tex._PixelsU8[idx + 0u] = FloatToByteSrgb(col.x);
      tex._PixelsU8[idx + 1u] = FloatToByteSrgb(col.y);
      tex._PixelsU8[idx + 2u] = FloatToByteSrgb(col.z);
      tex._PixelsU8[idx + 3u] = 255u;
    }
  }

  return ioAssets.AddTexture(std::move(tex), uri);
}

Core::MaterialHandle GetOrCreateMetricGridMaterial( Registry & ioAssets,
                                                    const Vec3 & iBaseColor,
                                                    float iSubGridM,
                                                    float iMajorGridM )
{
  const std::string matUri = MakeMetricGridMatUri(iBaseColor, iSubGridM, iMajorGridM);
  if ( const Core::MaterialHandle existing = ioAssets.FindMaterial(matUri); existing.IsValid() )
    return existing;

  const Core::TextureHandle texH = GetOrCreateMetricGridTexture(ioAssets, iBaseColor, iSubGridM, iMajorGridM);

  Material mat;
  mat._Name         = matUri;
  mat._Albedo       = Vec3(1.0f);
  mat._Roughness    = 0.78f;
  mat._Metallic     = 0.0f;
  mat._BaseColorTex = texH;
  return ioAssets.AddMaterial(std::move(mat), matUri);
}

// ----------------------------------------------------------------------------
// TryResolveProceduralUri
// ----------------------------------------------------------------------------
bool TryResolveProceduralUri( const std::string & iUri, Registry & ioAssets )
{
  if ( !StartsWith(iUri, "greybox://") )
    return false;

  const auto params = ParseQueryParams(iUri);

  if ( StartsWith(iUri, "greybox://box") )
  {
    const Vec3 sz(ParamFloat(params, "w", 2.0f), ParamFloat(params, "h", 2.0f), ParamFloat(params, "d", 2.0f));
    return GetOrCreateBox(ioAssets, sz).IsValid();
  }
  if ( StartsWith(iUri, "greybox://ramp") )
  {
    return GetOrCreateRamp(ioAssets,
                           ParamFloat(params, "w", 2.0f),
                           ParamFloat(params, "h", 2.0f),
                           ParamFloat(params, "d", 4.0f)).IsValid();
  }
  if ( StartsWith(iUri, "greybox://stairs") )
  {
    return GetOrCreateStairs(ioAssets,
                             ParamFloat(params, "w", 2.0f),
                             ParamFloat(params, "h", 2.0f),
                             ParamFloat(params, "d", 4.0f),
                             ParamUInt(params, "steps", 8u)).IsValid();
  }
  if ( StartsWith(iUri, "greybox://cylinder") )
  {
    return GetOrCreateCylinder(ioAssets,
                               ParamFloat(params, "r", 1.0f),
                               ParamFloat(params, "h", 2.0f),
                               ParamUInt(params, "sides", 24u)).IsValid();
  }
  if ( StartsWith(iUri, "greybox://arch") )
  {
    return GetOrCreateArch(ioAssets,
                           ParamFloat(params, "w", 4.0f),
                           ParamFloat(params, "h", 4.0f),
                           ParamFloat(params, "d", 1.0f),
                           ParamFloat(params, "ow", 2.4f),
                           ParamFloat(params, "oh", 3.2f),
                           ParamUInt(params, "sides", 16u)).IsValid();
  }
  if ( StartsWith(iUri, "greybox://sphere") )
  {
    const Vec2 uvScale(ParamFloat(params, "su", 2.0f), ParamFloat(params, "sv", 1.0f));
    return GetOrCreateSphere(ioAssets,
                             ParamFloat(params, "r", 1.0f),
                             ParamUInt(params, "slices", 64u),
                             ParamUInt(params, "stacks", 32u),
                             uvScale).IsValid();
  }
  if ( StartsWith(iUri, "greybox://grid_tex") )
  {
    const Vec3 col(ParamFloat(params, "r", 0.5f), ParamFloat(params, "g", 0.5f), ParamFloat(params, "b", 0.5f));
    return GetOrCreateMetricGridTexture(ioAssets, col, ParamFloat(params, "sub", 1.0f), ParamFloat(params, "maj", 5.0f)).IsValid();
  }
  if ( StartsWith(iUri, "greybox://grid_mat") )
  {
    const Vec3 col(ParamFloat(params, "r", 0.5f), ParamFloat(params, "g", 0.5f), ParamFloat(params, "b", 0.5f));
    return GetOrCreateMetricGridMaterial(ioAssets, col, ParamFloat(params, "sub", 1.0f), ParamFloat(params, "maj", 5.0f)).IsValid();
  }

  return false;
}

// ----------------------------------------------------------------------------
// SyncEntityGreyboxBrush
// ----------------------------------------------------------------------------
bool SyncEntityGreyboxBrush( World::EntityWorld & ioWorld,
                             Registry & ioAssets,
                             Core::EntityHandle iEntity )
{
  if ( !ioWorld.IsAlive(iEntity) )
    return false;

  const World::GreyboxBrushComponent * brush = ioWorld.GetComponent<World::GreyboxBrushComponent>(iEntity);
  if ( !brush )
    return false;

  Core::MeshHandle meshH;
  switch ( brush->_Shape )
  {
  case World::GreyboxShapeType::Ramp:
    meshH = GetOrCreateRamp(ioAssets, brush->_Dimensions.x, brush->_Dimensions.y, brush->_Dimensions.z);
    break;
  case World::GreyboxShapeType::Stairs:
    meshH = GetOrCreateStairs(ioAssets, brush->_Dimensions.x, brush->_Dimensions.y, brush->_Dimensions.z, brush->_StepCount);
    break;
  case World::GreyboxShapeType::Cylinder:
    meshH = GetOrCreateCylinder(ioAssets, 0.5f * brush->_Dimensions.x, brush->_Dimensions.y, brush->_Sides);
    break;
  case World::GreyboxShapeType::Arch:
    meshH = GetOrCreateArch(ioAssets,
                            brush->_Dimensions.x,
                            brush->_Dimensions.y,
                            brush->_Dimensions.z,
                            brush->_ArchOpeningWidth,
                            brush->_ArchOpeningHeight,
                            brush->_Sides);
    break;
  case World::GreyboxShapeType::Sphere:
    meshH = GetOrCreateSphere(ioAssets,
                              0.5f * brush->_Dimensions.x,
                              std::max(8u, brush->_Sides),
                              std::max(4u, brush->_Sides / 2u),
                              Vec2(2.0f, 1.0f));
    break;
  case World::GreyboxShapeType::Box:
  default:
    meshH = GetOrCreateBox(ioAssets, brush->_Dimensions);
    break;
  }

  const Core::MaterialHandle matH = GetOrCreateMetricGridMaterial(
    ioAssets, brush->_GridColor, brush->_SubGridMeters, brush->_MajorGridMeters);

  if ( World::RenderableComponent * existingRend = ioWorld.GetRenderable(iEntity) )
  {
    existingRend->_Mesh     = meshH;
    existingRend->_Material = matH;
    ioWorld.MarkRenderableDirty(iEntity);
  }
  else
  {
    World::RenderableComponent rend;
    rend._Mesh           = meshH;
    rend._Material       = matH;
    rend._Visible        = true;
    rend._CastShadow     = true;
    rend._ReceivesDecals = true;
    ioWorld.AddRenderable(iEntity, rend);
  }

  if ( brush->_AutoCollider )
  {
    if ( Physics::ColliderComponent * col = ioWorld.GetComponent<Physics::ColliderComponent>(iEntity) )
    {
      col->_Dirty = true;
    }
    else
    {
      Physics::ColliderComponent newCol;
      newCol._MotionType = Physics::MotionType::Static;
      if ( World::GreyboxShapeType::Box == brush->_Shape )
        newCol._ShapeType = Physics::ShapeType::Box;
      else if ( World::GreyboxShapeType::Sphere == brush->_Shape )
        newCol._ShapeType = Physics::ShapeType::Sphere;
      else
        newCol._ShapeType = Physics::ShapeType::AutoStaticMesh;
      newCol._HalfExtents = 0.5f * glm::max(brush->_Dimensions, Vec3(0.02f));
      newCol._Radius      = std::max(0.02f, 0.5f * brush->_Dimensions.x);
      newCol._Layer       = Physics::CollisionLayer::StaticWorld;
      newCol._Dirty       = true;
      ioWorld.AddComponent<Physics::ColliderComponent>(iEntity, newCol);
    }
  }

  return meshH.IsValid() && matH.IsValid();
}

} // namespace RTRT::Assets::GreyboxPrimitives
