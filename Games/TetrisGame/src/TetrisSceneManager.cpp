#include "TetrisSceneManager.h"

#include "Camera.h"
#include "Light.h"
#include "Material.h"
#include "Mesh.h"
#include "MeshInstance.h"
#include "PathUtils.h"
#include "ProceduralMesh.h"
#include "Renderer.h"
#include "Scene.h"
#include "TetrisPiece.h"

#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>

namespace Tetris
{
using namespace RTRT;

// ----------------------------------------------------------------------------
// Local Mesh Builders
// ----------------------------------------------------------------------------
struct MeshBuilder
{
  std::vector<Vec3>  _Vertices;
  std::vector<Vec3>  _Normals;
  std::vector<Vec2>  _UVs;
  std::vector<Vec3i> _Indices;

  int AddNormal( const Vec3 & iNorm )
  {
    _Normals.push_back(glm::normalize(iNorm));
    return static_cast<int>(_Normals.size()) - 1;
  }

  int AddUV( const Vec2 & iUV )
  {
    _UVs.push_back(iUV);
    return static_cast<int>(_UVs.size()) - 1;
  }

  int AddVertex( const Vec3 & iPos )
  {
    _Vertices.push_back(iPos);
    return static_cast<int>(_Vertices.size()) - 1;
  }

  void AddQuad( const Vec3 & iA, const Vec3 & iB, const Vec3 & iC, const Vec3 & iD, const Vec3 & iNorm )
  {
    const int normIdx = AddNormal(iNorm);
    const int uv0 = AddUV(Vec2(0.f, 0.f));
    const int uv1 = AddUV(Vec2(1.f, 0.f));
    const int uv2 = AddUV(Vec2(1.f, 1.f));
    const int uv3 = AddUV(Vec2(0.f, 1.f));

    const int v0 = AddVertex(iA);
    const int v1 = AddVertex(iB);
    const int v2 = AddVertex(iC);
    const int v3 = AddVertex(iD);

    // CCW triangle 1
    _Indices.push_back(Vec3i(v0, normIdx, uv0));
    _Indices.push_back(Vec3i(v1, normIdx, uv1));
    _Indices.push_back(Vec3i(v2, normIdx, uv2));

    // CCW triangle 2
    _Indices.push_back(Vec3i(v0, normIdx, uv0));
    _Indices.push_back(Vec3i(v2, normIdx, uv2));
    _Indices.push_back(Vec3i(v3, normIdx, uv3));
  }

  void AddBox( const Vec3 & iMin, const Vec3 & iMax )
  {
    // +X (Right)
    AddQuad(Vec3(iMax.x, iMin.y, iMin.z), Vec3(iMax.x, iMax.y, iMin.z), Vec3(iMax.x, iMax.y, iMax.z), Vec3(iMax.x, iMin.y, iMax.z), Vec3(1.f, 0.f, 0.f));
    // -X (Left)
    AddQuad(Vec3(iMin.x, iMin.y, iMax.z), Vec3(iMin.x, iMax.y, iMax.z), Vec3(iMin.x, iMax.y, iMin.z), Vec3(iMin.x, iMin.y, iMin.z), Vec3(-1.f, 0.f, 0.f));
    // +Y (Top)
    AddQuad(Vec3(iMin.x, iMax.y, iMin.z), Vec3(iMin.x, iMax.y, iMax.z), Vec3(iMax.x, iMax.y, iMax.z), Vec3(iMax.x, iMax.y, iMin.z), Vec3(0.f, 1.f, 0.f));
    // -Y (Bottom)
    AddQuad(Vec3(iMin.x, iMin.y, iMax.z), Vec3(iMin.x, iMin.y, iMin.z), Vec3(iMax.x, iMin.y, iMin.z), Vec3(iMax.x, iMin.y, iMax.z), Vec3(0.f, -1.f, 0.f));
    // +Z (Front)
    AddQuad(Vec3(iMin.x, iMin.y, iMax.z), Vec3(iMax.x, iMin.y, iMax.z), Vec3(iMax.x, iMax.y, iMax.z), Vec3(iMin.x, iMax.y, iMax.z), Vec3(0.f, 0.f, 1.f));
    // -Z (Back)
    AddQuad(Vec3(iMax.x, iMin.y, iMin.z), Vec3(iMin.x, iMin.y, iMin.z), Vec3(iMin.x, iMax.y, iMin.z), Vec3(iMax.x, iMax.y, iMin.z), Vec3(0.f, 0.f, -1.f));
  }
};

// ----------------------------------------------------------------------------
// GetBoardOrigin / CellToWorld
// ----------------------------------------------------------------------------
Vec3 TetrisSceneManager::GetBoardOrigin( int iPlayerIndex, int iNumPlayers )
{
  if ( iNumPlayers <= 1 )
    return Vec3(0.0f, 0.0f, 0.0f);
  return Vec3(( 0 == iPlayerIndex ) ? -12.5f : 12.5f, 0.0f, 0.0f);
}

Vec3 TetrisSceneManager::CellToWorld( int iX, int iY, const Vec3 & iBoardOrigin )
{
  // 10x20 visible board centered horizontally around iBoardOrigin.x with kCellPitch spacing
  // Rows y in [0..19] -> (y + 0.5f) * kCellPitch so row 0 base rests just above Y = 0.f
  return iBoardOrigin + Vec3(( static_cast<float>(iX) - 4.5f ) * kCellPitch,
                             ( static_cast<float>(iY) + 0.5f ) * kCellPitch,
                             0.0f);
}

// ----------------------------------------------------------------------------
// CTOR
// ----------------------------------------------------------------------------
TetrisSceneManager::TetrisSceneManager()
: _BgRng(std::random_device{}())
{
  for ( int i = 0; i < (int)TetrisPieceType::Count; ++i )
    _PieceMaterialIDs[i] = -1;

  _BackgroundNames =
  {
    "syferfontein_18d_clear_1k.hdr",
    "alps_field_2k.hdr",
    "konzerthaus_4k.hdr",
    "peppermint_powerplant_4k.hdr",
    "sunset.hdr",
    "artist_workshop_1k.hdr"
  };

  RefillBackgroundBag();
}

// ----------------------------------------------------------------------------
// DTOR
// ----------------------------------------------------------------------------
TetrisSceneManager::~TetrisSceneManager()
{
}

// ----------------------------------------------------------------------------
// RefillBackgroundBag
// ----------------------------------------------------------------------------
void TetrisSceneManager::RefillBackgroundBag()
{
  _BackgroundBag.clear();
  for ( int i = 0; i < static_cast<int>(_BackgroundNames.size()); ++i )
    _BackgroundBag.push_back(i);

  std::shuffle(_BackgroundBag.begin(), _BackgroundBag.end(), _BgRng);

  // Avoid repeating the currently active background at the seam between bags
  if ( ( _BackgroundBag.size() > 1 ) && ( _BackgroundBag.back() == _CurrentBgIndex ) )
    std::swap(_BackgroundBag.back(), _BackgroundBag.front());
}

// ----------------------------------------------------------------------------
// ApplyTitleBackground
// ----------------------------------------------------------------------------
void TetrisSceneManager::ApplyTitleBackground( Scene & ioScene, RenderSettings & ioSettings, Renderer * ioRenderer )
{
  _BaseSkyBoxRotation = 0.0f;
  ioSettings._SkyBoxRotation = 0.0f;

  if ( !_IsTitleBgActive || ( _CurrentBgIndex != 0 ) )
  {
    _CurrentBgIndex = 0;
    _IsTitleBgActive = true;
    const std::string envMapPath = PathUtils::GetEnvMapPath(_BackgroundNames[0]);
    if ( std::filesystem::exists(envMapPath) )
      ioScene.LoadEnvMap(envMapPath);

    if ( ioRenderer )
      ioRenderer->Notify(DirtyState::SceneEnvMap);
  }

  if ( ioRenderer )
    ioRenderer->Notify(DirtyState::RenderSettings);
}

// ----------------------------------------------------------------------------
// ApplyBackgroundByIndex
// ----------------------------------------------------------------------------
void TetrisSceneManager::ApplyBackgroundByIndex( int iIndex, Scene & ioScene, RenderSettings & ioSettings, Renderer * ioRenderer )
{
  if ( _BackgroundNames.empty() )
    return;

  const int clampedIdx = MathUtil::Clamp(iIndex, 0, static_cast<int>(_BackgroundNames.size()) - 1);
  const std::string envMapPath = PathUtils::GetEnvMapPath(_BackgroundNames[clampedIdx]);
  if ( !std::filesystem::exists(envMapPath) )
    return;

  _CurrentBgIndex = clampedIdx;
  _IsTitleBgActive = false;
  ioScene.LoadEnvMap(envMapPath);

  if ( ioRenderer )
  {
    ioRenderer->Notify(DirtyState::SceneEnvMap);
    ioRenderer->Notify(DirtyState::RenderSettings);
  }
}

// ----------------------------------------------------------------------------
// SelectNextRandomBackground
// ----------------------------------------------------------------------------
void TetrisSceneManager::SelectNextRandomBackground( Scene & ioScene, RenderSettings & ioSettings, Renderer * ioRenderer )
{
  if ( _BackgroundNames.empty() )
    return;

  if ( _BackgroundBag.empty() )
    RefillBackgroundBag();

  int nextIdx = _BackgroundBag.back();
  _BackgroundBag.pop_back();

  if ( ( nextIdx == _CurrentBgIndex ) && !_BackgroundBag.empty() )
  {
    const int altIdx = _BackgroundBag.back();
    _BackgroundBag.back() = nextIdx;
    nextIdx = altIdx;
  }

  std::uniform_real_distribution<float> rotDist(0.0f, 360.0f);
  _BaseSkyBoxRotation = rotDist(_BgRng);
  ioSettings._SkyBoxRotation = _BaseSkyBoxRotation;

  ApplyBackgroundByIndex(nextIdx, ioScene, ioSettings, ioRenderer);
}

// ----------------------------------------------------------------------------
// UpdateBackgroundMotion
// ----------------------------------------------------------------------------
void TetrisSceneManager::UpdateBackgroundMotion( RenderSettings & ioSettings, float iTime )
{
  if ( !_InGameCameraMotion || ( _BgMotionSpeed <= 0.001f ) )
    return;

  // Smoothly pan & sway the 360-degree HDR environment map while keeping the board fixed
  const float panDeg  = iTime * 2.4f * _BgMotionSpeed;
  const float swayDeg = std::sin(iTime * 0.38f) * 7.5f * _BgMotionSpeed;
  float rot = std::fmod(_BaseSkyBoxRotation + panDeg + swayDeg, 360.0f);
  if ( rot < 0.0f )
    rot += 360.0f;
  ioSettings._SkyBoxRotation = rot;
}

// ----------------------------------------------------------------------------
// CreateGhostCageMesh
// ----------------------------------------------------------------------------
Mesh * TetrisSceneManager::CreateGhostCageMesh( const std::string & iName, float iSize, float iThickness )
{
  MeshBuilder builder;
  const float h = iSize * 0.5f;
  const float t = std::max(0.01f, iThickness);

  // 12 rectangular border prisms forming a hollow cube cage
  // 4 edges parallel to X
  builder.AddBox(Vec3(-h,  h - t,  h - t), Vec3( h,  h,  h));
  builder.AddBox(Vec3(-h, -h,      h - t), Vec3( h, -h + t,  h));
  builder.AddBox(Vec3(-h,  h - t, -h),     Vec3( h,  h, -h + t));
  builder.AddBox(Vec3(-h, -h,     -h),     Vec3( h, -h + t, -h + t));

  // 4 edges parallel to Y
  builder.AddBox(Vec3(-h,     -h,  h - t), Vec3(-h + t,  h,  h));
  builder.AddBox(Vec3( h - t, -h,  h - t), Vec3( h,      h,  h));
  builder.AddBox(Vec3(-h,     -h, -h),     Vec3(-h + t,  h, -h + t));
  builder.AddBox(Vec3( h - t, -h, -h),     Vec3( h,      h, -h + t));

  // 4 edges parallel to Z
  builder.AddBox(Vec3(-h,      h - t, -h), Vec3(-h + t,  h,  h));
  builder.AddBox(Vec3( h - t,  h - t, -h), Vec3( h,      h,  h));
  builder.AddBox(Vec3(-h,     -h,     -h), Vec3(-h + t, -h + t,  h));
  builder.AddBox(Vec3( h - t, -h,     -h), Vec3( h,     -h + t,  h));

  return new Mesh(iName, builder._Vertices, builder._Normals, builder._UVs, builder._Indices);
}

// ----------------------------------------------------------------------------
// CreateEnclosureMesh
// ----------------------------------------------------------------------------
Mesh * TetrisSceneManager::CreateEnclosureMesh( const std::string & iName )
{
  MeshBuilder builder;
  const float hw      = kBoardHalfWidth;
  const float pillarW = 0.65f;
  const float topY    = kBoardInnerTopY;

  // Left Pillar
  builder.AddBox(Vec3(-hw - pillarW, -0.6f, -0.8f), Vec3(-hw, topY + 0.2f, 0.7f));
  // Right Pillar
  builder.AddBox(Vec3( hw,           -0.6f, -0.8f), Vec3( hw + pillarW, topY + 0.2f, 0.7f));
  // Bottom Base
  builder.AddBox(Vec3(-hw - pillarW, -1.2f, -0.8f), Vec3( hw + pillarW, 0.0f, 0.7f));
  // Top Cap
  builder.AddBox(Vec3(-hw - pillarW, topY,  -0.8f), Vec3( hw + pillarW, topY + 0.6f, 0.7f));

  // Hold queue top & lower shelf trims
  const float holdOuterX = -hw - pillarW - 4.55f;
  const float holdInnerX = -hw - pillarW - 0.15f;
  builder.AddBox(Vec3(holdOuterX, 13.3f * kCellPitch, -0.7f), Vec3(holdInnerX, 13.3f * kCellPitch + 0.3f, 0.3f));
  builder.AddBox(Vec3(holdOuterX, 19.5f * kCellPitch, -0.7f), Vec3(holdInnerX, 19.5f * kCellPitch + 0.3f, 0.3f));

  // Next queue top & lower shelf trims
  const float nextInnerX = hw + pillarW + 0.15f;
  const float nextOuterX = hw + pillarW + 4.55f;
  builder.AddBox(Vec3(nextInnerX,  4.2f * kCellPitch, -0.7f), Vec3(nextOuterX,  4.2f * kCellPitch + 0.3f, 0.3f));
  builder.AddBox(Vec3(nextInnerX, 19.5f * kCellPitch, -0.7f), Vec3(nextOuterX, 19.5f * kCellPitch + 0.3f, 0.3f));

  return new Mesh(iName, builder._Vertices, builder._Normals, builder._UVs, builder._Indices);
}

// ----------------------------------------------------------------------------
// CreateBackplateMesh
// ----------------------------------------------------------------------------
Mesh * TetrisSceneManager::CreateBackplateMesh( const std::string & iName )
{
  MeshBuilder builder;
  const float z    = -0.56f;
  const float hw   = kBoardHalfWidth;
  const float topY = kBoardInnerTopY;
  const Vec3 norm(0.f, 0.f, 1.f);

  // Translucent backplane behind the 10x21 matrix
  builder.AddQuad(Vec3(-hw, 0.0f, z), Vec3(hw, 0.0f, z), Vec3(hw, topY, z), Vec3(-hw, topY, z), norm);

  // Hold queue backing plane
  const float holdOuterX = -hw - 5.10f;
  const float holdInnerX = -hw - 0.90f;
  builder.AddQuad(Vec3(holdOuterX, 13.5f * kCellPitch, z), Vec3(holdInnerX, 13.5f * kCellPitch, z),
                  Vec3(holdInnerX, 19.5f * kCellPitch, z), Vec3(holdOuterX, 19.5f * kCellPitch, z), norm);

  // Next queue backing plane
  const float nextInnerX = hw + 0.90f;
  const float nextOuterX = hw + 5.10f;
  builder.AddQuad(Vec3(nextInnerX,  4.4f * kCellPitch, z), Vec3(nextOuterX,  4.4f * kCellPitch, z),
                  Vec3(nextOuterX, 19.5f * kCellPitch, z), Vec3(nextInnerX, 19.5f * kCellPitch, z), norm);

  return new Mesh(iName, builder._Vertices, builder._Normals, builder._UVs, builder._Indices);
}

// ----------------------------------------------------------------------------
// CreateSkylineMesh
// ----------------------------------------------------------------------------
Mesh * TetrisSceneManager::CreateSkylineMesh( const std::string & iName )
{
  MeshBuilder builder;
  const float hw   = kBoardHalfWidth;
  const float skyY = kBoardVisibleHeight;

  // Thin glowing Skyline indicator bar at row 20
  builder.AddBox(Vec3(-hw, skyY - 0.05f, -0.2f), Vec3(hw, skyY + 0.05f, 0.45f));

  return new Mesh(iName, builder._Vertices, builder._Normals, builder._UVs, builder._Indices);
}

// ----------------------------------------------------------------------------
// SetupMaterials
// ----------------------------------------------------------------------------
int TetrisSceneManager::SetupMaterials( Scene & ioScene )
{
  for ( int i = 1; i < (int)TetrisPieceType::Count; ++i )
  {
    const TetrisPieceType pieceType = static_cast<TetrisPieceType>(i);
    const Vec3 col = TetrisPiece::GetColor(pieceType);

    Material mat;
    mat._Albedo = col;
    mat._Roughness = 0.15f;
    mat._Clearcoat = 1.0f;
    mat._ClearcoatGloss = 0.95f;
    mat._Emission = col * 0.18f;

    _PieceMaterialIDs[i] = ioScene.AddMaterial(mat, std::string("__TetrisPiece_") + TetrisPiece::GetName(pieceType));
    if ( _PieceMaterialIDs[i] < 0 )
      return 1;
  }

  // Ghost Material: crisp tinted emissive frame
  {
    Material ghostMat;
    ghostMat._Albedo = Vec3(0.85f, 0.92f, 1.0f);
    ghostMat._Roughness = 0.10f;
    ghostMat._Clearcoat = 1.0f;
    ghostMat._Emission = Vec3(0.55f, 0.75f, 1.0f) * 0.6f;
    _GhostMaterialID = ioScene.AddMaterial(ghostMat, "__Tetris_Ghost");
  }

  // Chassis Material
  {
    Material chassis;
    chassis._Albedo = _BoardEdgeColor;
    chassis._Metallic = 0.85f;
    chassis._Roughness = 0.28f;
    chassis._Reflectance = 0.75f;
    _ChassisMaterialID = ioScene.AddMaterial(chassis, "__Tetris_Chassis");
  }

  // Backplate Material (translucent by default)
  {
    Material backplate;
    backplate._Albedo      = Vec3(0.025f, 0.030f, 0.042f);
    backplate._Roughness   = 0.16f;
    backplate._Opacity     = _BackplateOpacity;
    backplate._Metallic    = 0.25f * _BackplateOpacity;
    backplate._Reflectance = 0.35f * _BackplateOpacity;
    backplate._AlphaMode   = ( _BackplateOpacity >= 0.995f )
                             ? static_cast<float>(AlphaMode::Opaque)
                             : static_cast<float>(AlphaMode::Blend);
    _BackplateMaterialID = ioScene.AddMaterial(backplate, "__Tetris_Backplate");
  }

  // Skyline indicator
  {
    Material skyline;
    skyline._Albedo = Vec3(0.95f, 0.95f, 1.0f);
    skyline._Emission = Vec3(1.2f, 1.4f, 2.0f);
    _SkylineMaterialID = ioScene.AddMaterial(skyline, "__Tetris_Skyline");
  }

  // Line-clear Flash / Blink material
  {
    Material flashMat;
    flashMat._Albedo = Vec3(1.0f, 1.0f, 1.0f);
    flashMat._Roughness = 0.08f;
    flashMat._Clearcoat = 1.0f;
    flashMat._Emission = Vec3(2.8f, 3.1f, 3.6f);
    _FlashMaterialID = ioScene.AddMaterial(flashMat, "__Tetris_FlashWhite");
  }

  return 0;
}

// ----------------------------------------------------------------------------
// SetBackplateOpacity
// ----------------------------------------------------------------------------
void TetrisSceneManager::SetBackplateOpacity( Scene & ioScene, float iOpacity )
{
  _BackplateOpacity = std::clamp(iOpacity, 0.0f, 1.0f);

  std::vector<Material> & materials = ioScene.GetMaterials();
  if ( ( _BackplateMaterialID >= 0 ) && ( _BackplateMaterialID < static_cast<int>(materials.size()) ) )
  {
    Material & backplate   = materials[_BackplateMaterialID];
    backplate._Albedo      = Vec3(0.025f, 0.030f, 0.042f);
    backplate._Roughness   = 0.16f;
    backplate._Opacity     = _BackplateOpacity;
    backplate._Metallic    = 0.25f * _BackplateOpacity;
    backplate._Reflectance = 0.35f * _BackplateOpacity;
    backplate._AlphaMode   = ( _BackplateOpacity >= 0.995f )
                             ? static_cast<float>(AlphaMode::Opaque)
                             : static_cast<float>(AlphaMode::Blend);
  }
}

// ----------------------------------------------------------------------------
// SetBoardEdgeColor
// ----------------------------------------------------------------------------
void TetrisSceneManager::SetBoardEdgeColor( Scene & ioScene, const Vec3 & iColor )
{
  _BoardEdgeColor = iColor;

  std::vector<Material> & materials = ioScene.GetMaterials();
  if ( ( _ChassisMaterialID >= 0 ) && ( _ChassisMaterialID < static_cast<int>(materials.size()) ) )
  {
    Material & chassis = materials[_ChassisMaterialID];
    chassis._Albedo = _BoardEdgeColor;
  }
}

// ----------------------------------------------------------------------------
// SetMaterialPreset
// ----------------------------------------------------------------------------
void TetrisSceneManager::SetMaterialPreset( Scene & ioScene, TetrisMaterialPreset iPreset )
{
  _MaterialPreset = iPreset;
  std::vector<Material> & materials = ioScene.GetMaterials();

  for ( int i = 1; i < (int)TetrisPieceType::Count; ++i )
  {
    const int matID = _PieceMaterialIDs[i];
    if ( ( matID < 0 ) || ( matID >= static_cast<int>(materials.size()) ) )
      continue;

    const Vec3 col = TetrisPiece::GetColor(static_cast<TetrisPieceType>(i));
    Material & mat = materials[matID];

    switch ( _MaterialPreset )
    {
      case TetrisMaterialPreset::GlossyPlastic:
        mat._Albedo = col;
        mat._Roughness = 0.15f;
        mat._Metallic = 0.0f;
        mat._Clearcoat = 1.0f;
        mat._ClearcoatGloss = 0.95f;
        mat._SpecTrans = 0.0f;
        mat._Emission = col * 0.15f;
        break;

      case TetrisMaterialPreset::CrystalGlass:
        mat._Albedo = col * 0.1f;
        mat._Roughness = 0.04f;
        mat._Metallic = 0.0f;
        mat._Clearcoat = 1.0f;
        mat._ClearcoatGloss = 0.98f;
        mat._SpecTrans = 0.82f;
        mat._IOR = 1.52f;
        mat._MediumType = static_cast<float>(MediumType::Absorb);
        mat._MediumColor = col;
        mat._MediumDensity = 2.0f;
        mat._Emission = col * 0.05f;
        break;

      case TetrisMaterialPreset::CyberpunkNeon:
        mat._Albedo = col * 0.4f;
        mat._Roughness = 0.22f;
        mat._Metallic = 0.65f;
        mat._Clearcoat = 0.6f;
        mat._ClearcoatGloss = 0.8f;
        mat._SpecTrans = 0.0f;
        mat._Emission = col * 2.2f;
        break;

      case TetrisMaterialPreset::Metallic:
        mat._Albedo = col * 0.9f;
        mat._Roughness = 0.22f;
        mat._Metallic = 0.92f;
        mat._Clearcoat = 0.3f;
        mat._ClearcoatGloss = 0.7f;
        mat._Reflectance = 0.85f;
        mat._SpecTrans = 0.0f;
        mat._Emission = Vec3(0.0f);
        break;
    }
  }
}

// ----------------------------------------------------------------------------
// SetupLights
// ----------------------------------------------------------------------------
int TetrisSceneManager::SetupLights( Scene & ioScene )
{
  // 1. Key Directional Light
  Light sun;
  sun._Type = static_cast<float>(LightType::DistantLight);
  sun._Pos = Vec3(-0.35f, 0.85f, 0.40f);
  sun._Emission = Vec3(1.0f, 0.96f, 0.90f);
  sun._Intensity = 2.2f;
  sun._CastShadow = true;
  ioScene.AddLight(sun);

  for ( int p = 0; p < 2; ++p )
  {
    // 2. Active Piece Dynamic Light (SphereLight parented in front of the active tetromino)
    Light pieceLight;
    pieceLight._Type = static_cast<float>(LightType::SphereLight);
    pieceLight._Pos = Vec3(0.0f, 10.0f, 1.2f);
    pieceLight._Emission = Vec3(0.0f, 0.94f, 0.94f);
    pieceLight._Intensity = ( 0 == p ) ? 18.0f : 0.0f;
    pieceLight._Radius = 0.35f;
    pieceLight._Area = 4.0f * static_cast<float>(M_PI) * pieceLight._Radius * pieceLight._Radius;
    pieceLight._CastShadow = true;
    pieceLight._ShadowRadius = 8.0f;
    _ActivePieceLightIdx[p] = ioScene.GetNbLights();
    ioScene.AddLight(pieceLight);

    // 3. Impact Flash Light (Hard drop & line clear flare)
    Light flashLight;
    flashLight._Type = static_cast<float>(LightType::SphereLight);
    flashLight._Pos = Vec3(0.0f, 10.0f, 2.5f);
    flashLight._Emission = Vec3(1.0f, 1.0f, 1.0f);
    flashLight._Intensity = 0.0f;
    flashLight._Radius = 0.5f;
    flashLight._Area = 4.0f * static_cast<float>(M_PI) * flashLight._Radius * flashLight._Radius;
    flashLight._CastShadow = false;
    _LineClearLightIdx[p] = ioScene.GetNbLights();
    ioScene.AddLight(flashLight);
  }

  return 0;
}

// ----------------------------------------------------------------------------
// SetupInstances
// ----------------------------------------------------------------------------
int TetrisSceneManager::SetupInstances( Scene & ioScene )
{
  const Mat4x4 hiddenTransform = glm::translate(Vec3(0.f, -100.f, 0.f)) * glm::scale(Vec3(0.001f));
  const int defaultMatID = _PieceMaterialIDs[(int)TetrisPieceType::I];

  for ( int p = 0; p < 2; ++p )
  {
    const std::string pPrefix = "P" + std::to_string(p + 1) + "_";

    // 1. Matrix Pool: 10 x 22 = 220 instances (rows 0 to 21)
    _MatrixInstanceStart[p] = ioScene.GetNbMeshInstances();
    for ( int i = 0; i < 220; ++i )
    {
      MeshInstance inst(pPrefix + "MatrixCell_" + std::to_string(i), _BeveledCubeMeshID, defaultMatID, hiddenTransform);
      inst._Visible = false;
      ioScene.AddMeshInstance(inst);
    }

    // 2. Active Piece: 4 instances
    _ActiveInstanceStart[p] = ioScene.GetNbMeshInstances();
    for ( int i = 0; i < 4; ++i )
    {
      MeshInstance inst(pPrefix + "ActiveMino_" + std::to_string(i), _BeveledCubeMeshID, defaultMatID, hiddenTransform);
      inst._Visible = false;
      ioScene.AddMeshInstance(inst);
    }

    // 3. Ghost Piece: 4 instances (using ghost cage mesh)
    _GhostInstanceStart[p] = ioScene.GetNbMeshInstances();
    for ( int i = 0; i < 4; ++i )
    {
      MeshInstance inst(pPrefix + "GhostMino_" + std::to_string(i), _GhostCageMeshID, _GhostMaterialID, hiddenTransform);
      inst._Visible = false;
      ioScene.AddMeshInstance(inst);
    }

    // 4. Hold Piece: 4 instances
    _HoldInstanceStart[p] = ioScene.GetNbMeshInstances();
    for ( int i = 0; i < 4; ++i )
    {
      MeshInstance inst(pPrefix + "HoldMino_" + std::to_string(i), _BeveledCubeMeshID, defaultMatID, hiddenTransform);
      inst._Visible = false;
      ioScene.AddMeshInstance(inst);
    }

    // 5. Next Queue: 5 pieces x 4 minos = 20 instances
    _NextInstanceStart[p] = ioScene.GetNbMeshInstances();
    for ( int i = 0; i < 20; ++i )
    {
      MeshInstance inst(pPrefix + "NextMino_" + std::to_string(i), _BeveledCubeMeshID, defaultMatID, hiddenTransform);
      inst._Visible = false;
      ioScene.AddMeshInstance(inst);
    }

    // 6. Line Clear FX Pool: 4 rows x 10 minos = 40 instances
    _ClearFxInstanceStart[p] = ioScene.GetNbMeshInstances();
    for ( int i = 0; i < 40; ++i )
    {
      MeshInstance inst(pPrefix + "ClearFxMino_" + std::to_string(i), _BeveledCubeMeshID, defaultMatID, hiddenTransform);
      inst._Visible = false;
      ioScene.AddMeshInstance(inst);
    }

    // 7. Board Enclosure Chassis
    const bool showInitially = ( 0 == p );
    MeshInstance enclosureInst(pPrefix + "BoardEnclosure", _EnclosureMeshID, _ChassisMaterialID, showInitially ? Mat4x4(1.0f) : hiddenTransform);
    enclosureInst._Visible = showInitially;
    _EnclosureInstanceID[p] = ioScene.AddMeshInstance(enclosureInst);

    // 8. Backplate
    MeshInstance backplateInst(pPrefix + "BoardBackplate", _BackplateMeshID, _BackplateMaterialID, showInitially ? Mat4x4(1.0f) : hiddenTransform);
    backplateInst._Visible = showInitially;
    _BackplateInstanceID[p] = ioScene.AddMeshInstance(backplateInst);

    // 9. Skyline Indicator
    MeshInstance skylineInst(pPrefix + "SkylineIndicator", _SkylineMeshID, _SkylineMaterialID, showInitially ? Mat4x4(1.0f) : hiddenTransform);
    skylineInst._Visible = showInitially;
    _SkylineInstanceID[p] = ioScene.AddMeshInstance(skylineInst);
  }

  return 0;
}

// ----------------------------------------------------------------------------
// Initialize
// ----------------------------------------------------------------------------
int TetrisSceneManager::Initialize( Scene & ioScene )
{
  ioScene.Clear();

  // Create Procedural Meshes
  Mesh * beveledCube = ProceduralMesh::CreateBeveledCube("__TetrisBlockCube", 0.085f, 4);
  _BeveledCubeMeshID = ioScene.AddMesh(beveledCube);
  if ( _BeveledCubeMeshID < 0 )
  {
    delete beveledCube;
    return 1;
  }

  Mesh * ghostCage = CreateGhostCageMesh("__TetrisGhostCage", 0.94f, 0.07f);
  _GhostCageMeshID = ioScene.AddMesh(ghostCage);
  if ( _GhostCageMeshID < 0 )
  {
    delete ghostCage;
    return 1;
  }

  Mesh * enclosure = CreateEnclosureMesh("__TetrisEnclosure");
  _EnclosureMeshID = ioScene.AddMesh(enclosure);
  if ( _EnclosureMeshID < 0 )
  {
    delete enclosure;
    return 1;
  }

  Mesh * backplate = CreateBackplateMesh("__TetrisBackplate");
  _BackplateMeshID = ioScene.AddMesh(backplate);
  if ( _BackplateMeshID < 0 )
  {
    delete backplate;
    return 1;
  }

  Mesh * skyline = CreateSkylineMesh("__TetrisSkyline");
  _SkylineMeshID = ioScene.AddMesh(skyline);
  if ( _SkylineMeshID < 0 )
  {
    delete skyline;
    return 1;
  }

  // Setup Materials & Lights
  if ( 0 != SetupMaterials(ioScene) )
    return 1;
  if ( 0 != SetupLights(ioScene) )
    return 1;
  if ( 0 != SetupInstances(ioScene) )
    return 1;

  _World.Clear();
  for ( int p = 0; p < 2; ++p )
  {
    _BoardRootEntity[p] = _World.CreateEntity("TetrisBoard_P" + std::to_string(p + 1));
    _ClearFxEntities[p].fill(Core::EntityHandle::Invalid());
  }

  // Load environment map for reflection and ambient lighting
  const std::string envMapPath = PathUtils::GetEnvMapPath("syferfontein_18d_clear_1k.hdr");
  ioScene.LoadEnvMap(envMapPath);

  return 0;
}

// ----------------------------------------------------------------------------
// MaterialIDForPiece
// ----------------------------------------------------------------------------
int TetrisSceneManager::MaterialIDForPiece( TetrisPieceType iType ) const
{
  const int idx = (int)iType;
  if ( ( idx <= 0 ) || ( idx >= (int)TetrisPieceType::Count ) )
    return _ChassisMaterialID;
  return _PieceMaterialIDs[idx];
}

// ----------------------------------------------------------------------------
// ResetLineClearFx
// ----------------------------------------------------------------------------
void TetrisSceneManager::ResetLineClearFx( int iPlayerIndex )
{
  const int p = MathUtil::Clamp(iPlayerIndex, 0, 1);
  for ( size_t i = 0; i < _ClearFxBlocks[p].size(); ++i )
  {
    _ClearFxBlocks[p][i]._Active = false;
    if ( _World.IsAlive(_ClearFxEntities[p][i]) )
    {
      _World.DestroyEntity(_ClearFxEntities[p][i]);
      _ClearFxEntities[p][i] = Core::EntityHandle::Invalid();
    }
  }

  _RowVisualYOffset[p].fill(0.0f);
  _RowDropVelocity[p].fill(0.0f);
  _RowDropHoldTimer[p] = 0.0f;
}

// ----------------------------------------------------------------------------
// ResolveLineClearAnimMode
// ----------------------------------------------------------------------------
TetrisLineClearAnimMode TetrisSceneManager::ResolveLineClearAnimMode( int iNumLines, TetrisTSpinType iTSpin, bool iPerfectClear )
{
  if ( TetrisLineClearAnimMode::Dynamic == _LineClearAnimMode )
  {
    if ( iPerfectClear || ( TetrisTSpinType::None != iTSpin ) || ( iNumLines >= 4 ) )
      return TetrisLineClearAnimMode::BlockBurst;
    if ( 3 == iNumLines )
      return TetrisLineClearAnimMode::EdgeCascade;
    if ( 2 == iNumLines )
      return TetrisLineClearAnimMode::CenterWave;
    return TetrisLineClearAnimMode::ClassicBlink;
  }

  if ( TetrisLineClearAnimMode::Random == _LineClearAnimMode )
  {
    std::uniform_int_distribution<int> dist(1, 4);
    return static_cast<TetrisLineClearAnimMode>(dist(_BgRng));
  }

  return _LineClearAnimMode;
}

// ----------------------------------------------------------------------------
// TriggerLineClearFx
// ----------------------------------------------------------------------------
void TetrisSceneManager::TriggerLineClearFx( int iPlayerIndex, const TetrisGameLogic & iLogic, const Vec3 & iBoardOrigin )
{
  const int p = MathUtil::Clamp(iPlayerIndex, 0, 1);
  const std::vector<TetrisClearedRow> & clearedData = iLogic.GetLastClearedRowData();
  if ( clearedData.empty() )
    return;

  const int numLines = static_cast<int>(clearedData.size());
  const TetrisLineClearAnimMode resolvedMode = ResolveLineClearAnimMode(
    numLines,
    iLogic.GetLastClearTSpin(),
    iLogic.IsLastClearPerfect()
  );

  for ( int dstY = 0; dstY < 22; ++dstY )
  {
    int srcY = dstY;
    for ( const TetrisClearedRow & cr : clearedData )
    {
      if ( cr._RowY <= srcY )
        srcY++;
    }
    const int droppedCells = srcY - dstY;
    if ( droppedCells > 0 )
    {
      _RowVisualYOffset[p][dstY] += static_cast<float>(droppedCells) * kCellPitch;
      _RowDropVelocity[p][dstY]   = 0.0f;
    }
  }

  if ( TetrisLineClearAnimMode::ClassicBlink == resolvedMode )
    _RowDropHoldTimer[p] = 0.30f;
  else if ( TetrisLineClearAnimMode::CenterWave == resolvedMode )
    _RowDropHoldTimer[p] = 0.18f;
  else if ( TetrisLineClearAnimMode::EdgeCascade == resolvedMode )
    _RowDropHoldTimer[p] = 0.20f;
  else
    _RowDropHoldTimer[p] = 0.09f;

  for ( TetrisClearFxBlock & blk : _ClearFxBlocks[p] )
    blk._Active = false;

  std::uniform_real_distribution<float> jitterDist(-1.0f, 1.0f);
  int fxIdx = 0;

  for ( int r = 0; r < numLines; ++r )
  {
    const TetrisClearedRow & row = clearedData[r];
    for ( int x = 0; x < 10; ++x )
    {
      if ( fxIdx >= static_cast<int>(_ClearFxBlocks[p].size()) )
        break;

      const TetrisPieceType pType = row._Cells[x];
      if ( TetrisPieceType::None == pType )
        continue;

      TetrisClearFxBlock & blk = _ClearFxBlocks[p][fxIdx++];
      blk._Active      = true;
      blk._Mode        = resolvedMode;
      blk._PieceType   = pType;
      blk._GridX       = x;
      blk._GridY       = row._RowY;
      blk._Pos         = CellToWorld(x, row._RowY, iBoardOrigin);
      blk._EulerAngles = Vec3(0.0f);
      blk._Scale       = 0.92f;
      blk._Elapsed     = 0.0f;
      blk._Delay       = 0.0f;

      const float normX = ( static_cast<float>(x) - 4.5f ) / 4.5f;

      if ( TetrisLineClearAnimMode::ClassicBlink == resolvedMode )
      {
        blk._Duration   = 0.38f;
        blk._Vel        = Vec3(0.0f);
        blk._AngularVel = Vec3(0.0f);
      }
      else if ( TetrisLineClearAnimMode::BlockBurst == resolvedMode )
      {
        blk._Duration = 0.85f;
        blk._Vel = Vec3(
          normX * 10.5f + jitterDist(_BgRng) * 2.2f,
          6.0f + static_cast<float>(r) * 2.0f + std::fabs(jitterDist(_BgRng)) * 2.5f,
          5.0f + ( 1.0f - std::fabs(normX) ) * 4.2f + jitterDist(_BgRng) * 1.5f
        );
        blk._AngularVel = Vec3(
          7.0f + jitterDist(_BgRng) * 5.0f,
          normX * 9.0f + jitterDist(_BgRng) * 4.0f,
          -normX * 8.0f + jitterDist(_BgRng) * 4.0f
        );
      }
      else if ( TetrisLineClearAnimMode::EdgeCascade == resolvedMode )
      {
        const int distFromOuterEdge = ( x < 5 ) ? x : ( 9 - x );
        blk._Delay    = static_cast<float>(distFromOuterEdge) * 0.048f + static_cast<float>(r) * 0.025f;
        blk._Duration = blk._Delay + 0.72f;

        const float sideSign = ( x < 5 ) ? -1.0f : 1.0f;
        blk._Vel = Vec3(
          sideSign * ( 6.2f + static_cast<float>(4 - distFromOuterEdge) * 0.8f + std::fabs(jitterDist(_BgRng)) * 0.8f ),
          1.8f + static_cast<float>(r) * 0.8f,
          1.4f + std::fabs(jitterDist(_BgRng)) * 0.9f
        );
        blk._AngularVel = Vec3(
          2.5f + jitterDist(_BgRng) * 2.0f,
          sideSign * 3.0f,
          -sideSign * ( 7.5f + std::fabs(jitterDist(_BgRng)) * 2.5f )
        );
      }
      else // CenterWave
      {
        const float distFromCenter = std::fabs(static_cast<float>(x) - 4.5f) - 0.5f;
        blk._Delay    = distFromCenter * 0.040f + static_cast<float>(r) * 0.025f;
        blk._Duration = blk._Delay + 0.34f;
        blk._Vel      = Vec3(0.0f);
        blk._AngularVel = Vec3(10.0f, 18.0f, 0.0f);
      }
    }
  }
}

// ----------------------------------------------------------------------------
// UpdateAndSyncLineClearFx
// ----------------------------------------------------------------------------
void TetrisSceneManager::UpdateAndSyncLineClearFx( int iPlayerIndex, const Vec3 & iBoardOrigin, std::vector<MeshInstance> & ioInstances, float iDeltaTime )
{
  const int p = MathUtil::Clamp(iPlayerIndex, 0, 1);
  const Mat4x4 hiddenTransform = glm::translate(Vec3(0.f, -100.f, 0.f)) * glm::scale(Vec3(0.001f));

  if ( _RowDropHoldTimer[p] > 0.0f )
  {
    _RowDropHoldTimer[p] = std::max(0.0f, _RowDropHoldTimer[p] - iDeltaTime);
  }
  else
  {
    for ( int y = 0; y < 22; ++y )
    {
      if ( _RowVisualYOffset[p][y] > 0.0001f )
      {
        _RowDropVelocity[p][y] += 42.0f * iDeltaTime;
        _RowVisualYOffset[p][y] = std::max(0.0f, _RowVisualYOffset[p][y] - _RowDropVelocity[p][y] * iDeltaTime);
        if ( _RowVisualYOffset[p][y] <= 0.0001f )
        {
          _RowVisualYOffset[p][y] = 0.0f;
          _RowDropVelocity[p][y]  = 0.0f;
        }
      }
    }
  }

  for ( int i = 0; i < 40; ++i )
  {
    const int instID = _ClearFxInstanceStart[p] + i;
    if ( ( instID < 0 ) || ( instID >= static_cast<int>(ioInstances.size()) ) )
      continue;

    TetrisClearFxBlock & blk = _ClearFxBlocks[p][i];
    if ( !blk._Active )
    {
      ioInstances[instID]._Visible   = false;
      ioInstances[instID]._Transform = hiddenTransform;
      continue;
    }

    blk._Elapsed += iDeltaTime;
    if ( blk._Elapsed >= blk._Duration )
    {
      blk._Active                    = false;
      ioInstances[instID]._Visible   = false;
      ioInstances[instID]._Transform = hiddenTransform;
      continue;
    }

    int matID = MaterialIDForPiece(blk._PieceType);

    if ( TetrisLineClearAnimMode::ClassicBlink == blk._Mode )
    {
      if ( blk._Elapsed < 0.30f )
      {
        const int blinkPhase = static_cast<int>(blk._Elapsed / 0.05f);
        const bool isWhite   = ( ( blinkPhase % 2 ) == 0 );
        matID      = isWhite ? _FlashMaterialID : MaterialIDForPiece(blk._PieceType);
        blk._Scale = isWhite ? 0.955f : kBlockScale;
        blk._Pos   = CellToWorld(blk._GridX, blk._GridY, iBoardOrigin) + Vec3(0.f, 0.f, isWhite ? 0.14f : 0.0f);
      }
      else
      {
        const float shrinkT = MathUtil::Clamp(( blk._Elapsed - 0.30f ) / 0.08f, 0.0f, 1.0f);
        blk._Scale = kBlockScale * ( 1.0f - shrinkT );
      }
    }
    else if ( TetrisLineClearAnimMode::BlockBurst == blk._Mode )
    {
      if ( blk._Elapsed < 0.06f )
      {
        matID      = _FlashMaterialID;
        blk._Scale = 0.955f;
      }
      else
      {
        blk._Vel.y       -= 32.0f * iDeltaTime;
        blk._Pos         += blk._Vel * iDeltaTime;
        blk._EulerAngles += blk._AngularVel * iDeltaTime;

        const float rem = blk._Duration - blk._Elapsed;
        if ( rem < 0.25f )
          blk._Scale = kBlockScale * MathUtil::Clamp(rem / 0.25f, 0.0f, 1.0f);
        else
          blk._Scale = kBlockScale;
      }
    }
    else if ( TetrisLineClearAnimMode::EdgeCascade == blk._Mode )
    {
      if ( blk._Elapsed < blk._Delay )
      {
        const bool preFlash = ( ( blk._Delay - blk._Elapsed ) < 0.045f );
        matID      = preFlash ? _FlashMaterialID : MaterialIDForPiece(blk._PieceType);
        blk._Scale = preFlash ? 0.95f : kBlockScale;
      }
      else
      {
        const float activeT = blk._Elapsed - blk._Delay;
        if ( activeT < 0.04f )
          matID = _FlashMaterialID;

        blk._Vel.y       -= 35.0f * iDeltaTime;
        blk._Pos         += blk._Vel * iDeltaTime;
        blk._EulerAngles += blk._AngularVel * iDeltaTime;

        const float rem = blk._Duration - blk._Elapsed;
        if ( rem < 0.22f )
          blk._Scale = kBlockScale * MathUtil::Clamp(rem / 0.22f, 0.0f, 1.0f);
        else
          blk._Scale = kBlockScale;
      }
    }
    else // CenterWave
    {
      if ( blk._Elapsed >= blk._Delay )
      {
        const float localDur = std::max(0.01f, blk._Duration - blk._Delay);
        const float localT   = MathUtil::Clamp(( blk._Elapsed - blk._Delay ) / localDur, 0.0f, 1.0f);
        if ( localT < 0.28f )
          matID = _FlashMaterialID;

        const Vec3 basePos = CellToWorld(blk._GridX, blk._GridY, iBoardOrigin);
        blk._Pos         = basePos + Vec3(0.0f, 0.0f, std::sin(localT * static_cast<float>(M_PI)) * 1.15f);
        blk._EulerAngles = Vec3(localT * 3.14159f, localT * 6.28318f, 0.0f);
        blk._Scale       = 0.94f * ( 1.0f - localT * localT );
      }
    }

    if ( !_World.IsAlive(_ClearFxEntities[p][i]) )
    {
      _ClearFxEntities[p][i] = _World.CreateEntity("ClearFx_" + std::to_string(p) + "_" + std::to_string(i));
      _World.SetParent(_ClearFxEntities[p][i], _BoardRootEntity[p]);
    }
    if ( World::TransformComponent * tr = _World.GetTransform(_ClearFxEntities[p][i]) )
    {
      tr->_LocalPos   = blk._Pos - iBoardOrigin;
      tr->_LocalScale = Vec3(blk._Scale);
      _World.MarkTransformDirty(_ClearFxEntities[p][i]);
    }

    Mat4x4 rotMat = glm::rotate(blk._EulerAngles.z, Vec3(0.f, 0.f, 1.f))
                  * glm::rotate(blk._EulerAngles.y, Vec3(0.f, 1.f, 0.f))
                  * glm::rotate(blk._EulerAngles.x, Vec3(1.f, 0.f, 0.f));

    ioInstances[instID]._Visible    = ( blk._Scale > 0.01f );
    ioInstances[instID]._MaterialID = matID;
    ioInstances[instID]._Transform  = glm::translate(blk._Pos) * rotMat * glm::scale(Vec3(blk._Scale));
  }

  _World.UpdateTransformHierarchy();
}

// ----------------------------------------------------------------------------
// HideBoard
// ----------------------------------------------------------------------------
void TetrisSceneManager::HideBoard( int iPlayerIndex, Scene & ioScene )
{
  const int p = MathUtil::Clamp(iPlayerIndex, 0, 1);
  std::vector<MeshInstance> & instances = ioScene.GetMeshInstances();
  const Mat4x4 hiddenTransform = glm::translate(Vec3(0.f, -100.f, 0.f)) * glm::scale(Vec3(0.001f));

  auto hideRange = [&]( int iStart, int iCount )
  {
    for ( int i = 0; i < iCount; ++i )
    {
      const int idx = iStart + i;
      if ( ( idx >= 0 ) && ( idx < static_cast<int>(instances.size()) ) )
      {
        instances[idx]._Visible   = false;
        instances[idx]._Transform = hiddenTransform;
      }
    }
  };

  hideRange(_MatrixInstanceStart[p],  220);
  hideRange(_ActiveInstanceStart[p],  4);
  hideRange(_GhostInstanceStart[p],   4);
  hideRange(_HoldInstanceStart[p],    4);
  hideRange(_NextInstanceStart[p],    20);
  hideRange(_ClearFxInstanceStart[p], 40);
  hideRange(_EnclosureInstanceID[p],  1);
  hideRange(_BackplateInstanceID[p],  1);
  hideRange(_SkylineInstanceID[p],    1);

  Light * pieceLight = ioScene.GetLight(_ActivePieceLightIdx[p]);
  if ( pieceLight )
    pieceLight->_Intensity = 0.0f;

  Light * flashLight = ioScene.GetLight(_LineClearLightIdx[p]);
  if ( flashLight )
    flashLight->_Intensity = 0.0f;
}

// ----------------------------------------------------------------------------
// SyncSingleBoard
// ----------------------------------------------------------------------------
void TetrisSceneManager::SyncSingleBoard( int iPlayerIndex,
                                          const Vec3 & iBoardOrigin,
                                          Scene & ioScene,
                                          const TetrisGameLogic & iLogic,
                                          float iDeltaTime )
{
  const int p = MathUtil::Clamp(iPlayerIndex, 0, 1);
  std::vector<MeshInstance> & instances = ioScene.GetMeshInstances();
  const TetrisMatrix & matrix = iLogic.GetMatrix();
  const Mat4x4 hiddenTransform = glm::translate(Vec3(0.f, -100.f, 0.f)) * glm::scale(Vec3(0.001f));
  const Mat4x4 boardTransform  = glm::translate(iBoardOrigin);

  if ( ( _EnclosureInstanceID[p] >= 0 ) && ( _EnclosureInstanceID[p] < static_cast<int>(instances.size()) ) )
  {
    instances[_EnclosureInstanceID[p]]._Visible   = true;
    instances[_EnclosureInstanceID[p]]._Transform = boardTransform;
  }
  if ( ( _BackplateInstanceID[p] >= 0 ) && ( _BackplateInstanceID[p] < static_cast<int>(instances.size()) ) )
  {
    const bool showBackplate = ( _BackplateOpacity > 0.005f );
    instances[_BackplateInstanceID[p]]._Visible   = showBackplate;
    instances[_BackplateInstanceID[p]]._Transform = showBackplate ? boardTransform : hiddenTransform;
  }
  if ( ( _SkylineInstanceID[p] >= 0 ) && ( _SkylineInstanceID[p] < static_cast<int>(instances.size()) ) )
  {
    instances[_SkylineInstanceID[p]]._Visible   = true;
    instances[_SkylineInstanceID[p]]._Transform = boardTransform;
  }

  const unsigned int curClearEventId = iLogic.GetLineClearEventId();
  if ( ( iLogic.GetElapsedTime() < 0.02 ) && ( 0 == iLogic.GetLinesCleared() ) )
  {
    ResetLineClearFx(p);
    _LastSeenClearEventId[p] = curClearEventId;
  }
  else if ( curClearEventId != _LastSeenClearEventId[p] )
  {
    _LastSeenClearEventId[p] = curClearEventId;
    TriggerLineClearFx(p, iLogic, iBoardOrigin);
  }

  UpdateAndSyncLineClearFx(p, iBoardOrigin, instances, iDeltaTime);

  // 1. Synchronize locked matrix blocks (rows 0 to 21)
  int cellInstanceIdx = 0;
  for ( int y = 0; y < 22; ++y )
  {
    const float visualYOffset = _RowVisualYOffset[p][y];
    for ( int x = 0; x < 10; ++x )
    {
      const int instID = _MatrixInstanceStart[p] + cellInstanceIdx++;
      if ( ( instID < 0 ) || ( instID >= static_cast<int>(instances.size()) ) )
        continue;

      const TetrisPieceType cellType = matrix.GetCell(x, y);
      if ( TetrisPieceType::None != cellType )
      {
        instances[instID]._Visible    = true;
        instances[instID]._MaterialID = MaterialIDForPiece(cellType);
        instances[instID]._Transform  = glm::translate(CellToWorld(x, y, iBoardOrigin) + Vec3(0.0f, visualYOffset, 0.0f)) * glm::scale(Vec3(kBlockScale));
      }
      else
      {
        instances[instID]._Visible   = false;
        instances[instID]._Transform = hiddenTransform;
      }
    }
  }

  // 2. Synchronize Active Piece
  const TetrisPieceType activePiece = iLogic.GetActivePiece();
  const TetrisRotation activeRot    = iLogic.GetActiveRotation();
  const Vec2i & activeOrigin        = iLogic.GetActiveOrigin();
  const bool hasActive              = ( TetrisPieceType::None != activePiece ) && !iLogic.IsGameOver();

  if ( hasActive )
  {
    const std::array<Vec2i, 4> & minos = TetrisPiece::GetMinos(activePiece, activeRot);
    const int activeMatID = MaterialIDForPiece(activePiece);

    for ( int i = 0; i < 4; ++i )
    {
      const int instID = _ActiveInstanceStart[p] + i;
      if ( ( instID < 0 ) || ( instID >= static_cast<int>(instances.size()) ) )
        continue;

      instances[instID]._Visible    = true;
      instances[instID]._MaterialID = activeMatID;
      instances[instID]._Transform  = glm::translate(CellToWorld(activeOrigin.x + minos[i].x, activeOrigin.y + minos[i].y, iBoardOrigin)) * glm::scale(Vec3(kBlockScale));
    }
  }
  else
  {
    for ( int i = 0; i < 4; ++i )
    {
      const int instID = _ActiveInstanceStart[p] + i;
      if ( ( instID >= 0 ) && ( instID < static_cast<int>(instances.size()) ) )
      {
        instances[instID]._Visible   = false;
        instances[instID]._Transform = hiddenTransform;
      }
    }
  }

  // 3. Synchronize Ghost Piece
  const int ghostY     = iLogic.GetGhostY();
  const bool showGhost = _ShowGhost && hasActive && ( ghostY < activeOrigin.y );

  for ( int i = 0; i < 4; ++i )
  {
    const int instID = _GhostInstanceStart[p] + i;
    if ( ( instID < 0 ) || ( instID >= static_cast<int>(instances.size()) ) )
      continue;

    if ( showGhost )
    {
      const std::array<Vec2i, 4> & minos = TetrisPiece::GetMinos(activePiece, activeRot);
      instances[instID]._Visible    = true;
      instances[instID]._MaterialID = _GhostMaterialID;
      instances[instID]._Transform  = glm::translate(CellToWorld(activeOrigin.x + minos[i].x, ghostY + minos[i].y, iBoardOrigin));
    }
    else
    {
      instances[instID]._Visible   = false;
      instances[instID]._Transform = hiddenTransform;
    }
  }

  // 4. Synchronize Hold Piece
  const float previewBlockScale   = 0.85f * 0.97f;
  const float previewPitch        = 0.85f * 0.985f;
  const float sideCenterOffset    = kBoardHalfWidth + 3.0f;
  const TetrisPieceType holdPiece = iLogic.GetHoldPiece();
  if ( TetrisPieceType::None != holdPiece )
  {
    const std::array<Vec2i, 4> & minos = TetrisPiece::GetMinos(holdPiece, TetrisRotation::Spawn);
    const int holdMatID                = MaterialIDForPiece(holdPiece);
    const Vec3 holdCenter              = iBoardOrigin + Vec3(-sideCenterOffset, 16.5f * kCellPitch, 0.0f);
    const float xCenterOffset          = (TetrisPieceType::I == holdPiece) ? 1.5f : ((TetrisPieceType::O == holdPiece) ? 0.5f : 1.0f);
    const float yCenterOffset          = (TetrisPieceType::I == holdPiece) ? 2.5f : ((TetrisPieceType::O == holdPiece) ? 1.5f : 1.0f);

    for ( int i = 0; i < 4; ++i )
    {
      const int instID = _HoldInstanceStart[p] + i;
      if ( ( instID < 0 ) || ( instID >= static_cast<int>(instances.size()) ) )
        continue;

      const Vec3 localOffset(
        ( static_cast<float>(minos[i].x) - xCenterOffset ) * previewPitch,
        ( static_cast<float>(minos[i].y) - yCenterOffset ) * previewPitch,
        0.0f
      );

      instances[instID]._Visible    = true;
      instances[instID]._MaterialID = holdMatID;
      instances[instID]._Transform  = glm::translate(holdCenter + localOffset)
                                    * glm::scale(Vec3(previewBlockScale));
    }
  }
  else
  {
    for ( int i = 0; i < 4; ++i )
    {
      const int instID = _HoldInstanceStart[p] + i;
      if ( ( instID >= 0 ) && ( instID < static_cast<int>(instances.size()) ) )
      {
        instances[instID]._Visible   = false;
        instances[instID]._Transform = hiddenTransform;
      }
    }
  }

  // 5. Synchronize Next Queue (5 previews)
  const float nextBaseY[5] = { 17.2f * kCellPitch, 14.3f * kCellPitch, 11.4f * kCellPitch, 8.5f * kCellPitch, 5.6f * kCellPitch };
  for ( int queueIdx = 0; queueIdx < 5; ++queueIdx )
  {
    const TetrisPieceType nextPiece = iLogic.PeekNextPiece(queueIdx);
    if ( TetrisPieceType::None != nextPiece )
    {
      const std::array<Vec2i, 4> & minos = TetrisPiece::GetMinos(nextPiece, TetrisRotation::Spawn);
      const int nextMatID                = MaterialIDForPiece(nextPiece);
      const Vec3 nextCenter              = iBoardOrigin + Vec3(sideCenterOffset, nextBaseY[queueIdx], 0.0f);
      const float xCenterOffset          = (TetrisPieceType::I == nextPiece) ? 1.5f : ((TetrisPieceType::O == nextPiece) ? 0.5f : 1.0f);
      const float yCenterOffset          = (TetrisPieceType::I == nextPiece) ? 2.5f : ((TetrisPieceType::O == nextPiece) ? 1.5f : 1.0f);

      for ( int m = 0; m < 4; ++m )
      {
        const int instID = _NextInstanceStart[p] + queueIdx * 4 + m;
        if ( ( instID < 0 ) || ( instID >= static_cast<int>(instances.size()) ) )
          continue;

        const Vec3 localOffset(
          ( static_cast<float>(minos[m].x) - xCenterOffset ) * previewPitch,
          ( static_cast<float>(minos[m].y) - yCenterOffset ) * previewPitch,
          0.0f
        );

        instances[instID]._Visible    = true;
        instances[instID]._MaterialID = nextMatID;
        instances[instID]._Transform  = glm::translate(nextCenter + localOffset)
                                      * glm::scale(Vec3(previewBlockScale));
      }
    }
    else
    {
      for ( int m = 0; m < 4; ++m )
      {
        const int instID = _NextInstanceStart[p] + queueIdx * 4 + m;
        if ( ( instID >= 0 ) && ( instID < static_cast<int>(instances.size()) ) )
        {
          instances[instID]._Visible   = false;
          instances[instID]._Transform = hiddenTransform;
        }
      }
    }
  }

  // 6. Update Dynamic Lights
  Light * pieceLight = ioScene.GetLight(_ActivePieceLightIdx[p]);
  if ( pieceLight )
  {
    if ( hasActive && _DynamicPieceLighting )
    {
      const Vec3 pieceWorldPos = CellToWorld(activeOrigin.x + 1, activeOrigin.y + 1, iBoardOrigin);
      pieceLight->_Pos       = pieceWorldPos + Vec3(0.f, 0.f, 1.2f);
      pieceLight->_Emission  = TetrisPiece::GetColor(activePiece);
      pieceLight->_Intensity = 18.0f;
    }
    else
    {
      pieceLight->_Intensity = 0.0f;
    }
  }

  Light * flashLight = ioScene.GetLight(_LineClearLightIdx[p]);
  if ( flashLight )
  {
    const float shake = iLogic.GetScreenShakeImpulse();
    if ( shake > 0.01f )
    {
      _FlashLightIntensity[p] = shake * 45.0f;
      flashLight->_Intensity  = _FlashLightIntensity[p];
      flashLight->_Pos        = iBoardOrigin + Vec3(0.0f, kBoardVisibleHeight * 0.5f, 2.0f);
    }
    else
    {
      _FlashLightIntensity[p] = std::max(0.0f, _FlashLightIntensity[p] - iDeltaTime * 60.0f);
      flashLight->_Intensity  = _FlashLightIntensity[p];
    }
  }
}

// ----------------------------------------------------------------------------
// SyncScene
// ----------------------------------------------------------------------------
int TetrisSceneManager::SyncScene( Scene & ioScene, const TetrisGameLogic & iLogic, float iDeltaTime )
{
  return SyncScene(ioScene, &iLogic, 1, iDeltaTime);
}

int TetrisSceneManager::SyncScene( Scene & ioScene, const TetrisGameLogic * iLogics, int iNumPlayers, float iDeltaTime )
{
  if ( !iLogics )
    return 1;

  const int numPlayers = MathUtil::Clamp(iNumPlayers, 1, 2);
  for ( int p = 0; p < numPlayers; ++p )
  {
    const Vec3 boardOrigin = GetBoardOrigin(p, numPlayers);
    SyncSingleBoard(p, boardOrigin, ioScene, iLogics[p], iDeltaTime);
  }

  if ( numPlayers < 2 )
    HideBoard(1, ioScene);

  return 0;
}

// ----------------------------------------------------------------------------
// Orbit Manipulation
// ----------------------------------------------------------------------------
void TetrisSceneManager::OrbitYawPitch( float iDeltaYaw, float iDeltaPitch )
{
  _OrbitYaw += iDeltaYaw;
  _OrbitPitch = MathUtil::Clamp(_OrbitPitch + iDeltaPitch, -75.f, 75.f);
}

void TetrisSceneManager::OrbitZoom( float iDeltaRadius )
{
  _OrbitRadius = MathUtil::Clamp(_OrbitRadius - iDeltaRadius, 10.f, 65.f);
}

// ----------------------------------------------------------------------------
// SyncCamera
// ----------------------------------------------------------------------------
int TetrisSceneManager::SyncCamera( Scene & ioScene, const TetrisGameLogic & iLogic )
{
  return SyncCamera(ioScene, &iLogic, 1);
}

int TetrisSceneManager::SyncCamera( Scene & ioScene, const TetrisGameLogic * iLogics, int iNumPlayers )
{
  if ( !iLogics )
    return 1;

  Camera & camera = ioScene.GetCamera();
  const Vec3 lookAtTarget(0.0f, kBoardVisibleHeight * 0.5f, 0.0f);
  const int numPlayers = MathUtil::Clamp(iNumPlayers, 1, 2);

  const float curTime = static_cast<float>(glfwGetTime());

  float shake = iLogics[0].GetScreenShakeImpulse();
  if ( numPlayers >= 2 )
    shake = std::max(shake, iLogics[1].GetScreenShakeImpulse());

  const Vec3 shakeOffset(std::sin(curTime * 45.0f) * shake * 0.15f,
                         std::cos(curTime * 50.0f) * shake * 0.22f,
                         0.0f);

  Vec3 motionOffset(0.0f);
  if ( _InGameCameraMotion && ( _BoardSwayAmplitude > 0.001f ) )
  {
    const bool hasActive = ( TetrisPieceType::None != iLogics[0].GetActivePiece() ) && !iLogics[0].IsGameOver();
    const float pieceLeanX = ( ( 1 == numPlayers ) && hasActive )
      ? ( static_cast<float>(iLogics[0].GetActiveOrigin().x) - 3.5f ) * 0.16f
      : 0.0f;

    motionOffset.x = ( std::cos(curTime * 0.23f) * 2.6f + std::sin(curTime * 0.53f) * 0.9f + pieceLeanX ) * _BoardSwayAmplitude;
    motionOffset.y = ( std::sin(curTime * 0.37f) * 2.0f + std::cos(curTime * 0.19f) * 0.8f ) * _BoardSwayAmplitude;
    motionOffset.z = ( std::sin(curTime * 0.29f) * 1.2f ) * _BoardSwayAmplitude;
  }

  const float zDistFrontal   = ( numPlayers >= 2 ) ? 40.0f : 27.0f;
  const float zDistIsometric = ( numPlayers >= 2 ) ? 38.0f : 26.0f;
  const float xDistIsometric = ( numPlayers >= 2 ) ? 15.5f : 11.5f;

  if ( TetrisCameraPreset::Isometric == _CameraPreset )
  {
    camera.Initialize(Vec3(xDistIsometric, 13.5f * kCellPitch, zDistIsometric) + motionOffset + shakeOffset, lookAtTarget, 74.0f);
  }
  else if ( TetrisCameraPreset::FreeOrbit == _CameraPreset )
  {
    const float yawRad   = MathUtil::ToRadians(_OrbitYaw);
    const float pitchRad = MathUtil::ToRadians(_OrbitPitch);
    const float radius   = ( numPlayers >= 2 ) ? std::max(_OrbitRadius, 36.0f) : _OrbitRadius;
    const Vec3 eyePos    = lookAtTarget + Vec3(
      radius * std::sin(yawRad) * std::cos(pitchRad),
      radius * std::sin(pitchRad),
      radius * std::cos(yawRad) * std::cos(pitchRad)
    );
    camera.Initialize(eyePos + shakeOffset, lookAtTarget, 76.0f);
  }
  else // Frontal3D
  {
    camera.Initialize(Vec3(0.0f, kBoardVisibleHeight * 0.5f, zDistFrontal) + motionOffset + shakeOffset, lookAtTarget, 76.0f);
  }

  camera.SetZNearFar(0.1f, 150.0f);
  return 0;
}

// ----------------------------------------------------------------------------
// SyncTitleShowcase
// ----------------------------------------------------------------------------
int TetrisSceneManager::SyncTitleShowcase( Scene & ioScene, float iTime )
{
  std::vector<MeshInstance> & instances = ioScene.GetMeshInstances();
  const Mat4x4 hiddenTransform = glm::translate(Vec3(0.f, -100.f, 0.f)) * glm::scale(Vec3(0.001f));

  // Hide board enclosure & preview instances during Title Screen showcase
  for ( int i = 0; i < static_cast<int>(instances.size()); ++i )
  {
    instances[i]._Visible = false;
    instances[i]._Transform = hiddenTransform;
  }

  // 3x5 voxel bitmaps (row 0 = bottom, row 4 = top) for "T E T R I S"
  struct VoxelLetter
  {
    TetrisPieceType _ColorType;
    unsigned char   _Rows[5];
  };

  static const VoxelLetter letters[6] =
  {
    { TetrisPieceType::I, { 0b010, 0b010, 0b010, 0b010, 0b111 } }, // T (Cyan)
    { TetrisPieceType::J, { 0b111, 0b100, 0b111, 0b100, 0b111 } }, // E (Blue)
    { TetrisPieceType::L, { 0b010, 0b010, 0b010, 0b010, 0b111 } }, // T (Orange)
    { TetrisPieceType::O, { 0b101, 0b101, 0b110, 0b101, 0b110 } }, // R (Yellow)
    { TetrisPieceType::S, { 0b111, 0b010, 0b010, 0b010, 0b111 } }, // I (Green)
    { TetrisPieceType::T, { 0b110, 0b001, 0b010, 0b100, 0b011 } }  // S (Purple)
  };

  int poolCursor = _MatrixInstanceStart[0];
  const int poolEnd = _MatrixInstanceStart[0] + 220;

  // 1. Place 3D "TETRIS" voxel sculpture across upper stage
  const float totalWidth = 6.0f * 3.0f + 5.0f * 1.2f; // 24.0 units
  const float startX = -totalWidth * 0.5f + 0.5f;
  const float baseY  = 16.0f;

  for ( int l = 0; l < 6; ++l )
  {
    const VoxelLetter & letter = letters[l];
    const int matID = MaterialIDForPiece(letter._ColorType);
    const float letterX = startX + static_cast<float>(l) * 4.2f;

    for ( int row = 0; row < 5; ++row )
    {
      for ( int col = 0; col < 3; ++col )
      {
        const bool filled = ( ( letter._Rows[row] >> ( 2 - col ) ) & 1 ) != 0;
        if ( !filled || ( poolCursor >= poolEnd ) || ( poolCursor >= static_cast<int>(instances.size()) ) )
          continue;

        const float wx = letterX + static_cast<float>(col) * kCellPitch;
        const float wy = baseY + static_cast<float>(row) * kCellPitch;
        const float waveY = std::sin(iTime * 2.2f + wx * 0.35f) * 0.35f;
        const float waveZ = std::cos(iTime * 1.8f + wx * 0.30f) * 0.30f - 1.5f;

        MeshInstance & inst = instances[poolCursor++];
        inst._Visible = true;
        inst._MaterialID = matID;
        inst._Transform = glm::translate(Vec3(wx, wy + waveY, waveZ)) * glm::scale(Vec3(kBlockScale));
      }
    }
  }

  // 2. Place orbiting 3D Tetromino carousel in the lower/background stage
  const int numOrbitPieces = 7;
  const float orbitRadiusX = 13.5f;
  const float orbitRadiusZ = 7.5f;

  for ( int p = 0; p < numOrbitPieces; ++p )
  {
    const TetrisPieceType pieceType = static_cast<TetrisPieceType>(p + 1);
    const int matID = MaterialIDForPiece(pieceType);
    const std::array<Vec2i, 4> & minos = TetrisPiece::GetMinos(pieceType, TetrisRotation::Spawn);

    const float angle = iTime * 0.45f + static_cast<float>(p) * ( 2.0f * static_cast<float>(M_PI) / static_cast<float>(numOrbitPieces) );
    const Vec3 clusterCenter(
      std::cos(angle) * orbitRadiusX,
      5.8f + std::sin(iTime * 1.5f + static_cast<float>(p)) * 1.4f,
      std::sin(angle) * orbitRadiusZ - 3.5f
    );

    const Mat4x4 clusterRot = glm::rotate(iTime * 0.9f + static_cast<float>(p), Vec3(0.3f, 1.0f, 0.2f));

    for ( int m = 0; m < 4; ++m )
    {
      if ( ( poolCursor >= poolEnd ) || ( poolCursor >= static_cast<int>(instances.size()) ) )
        break;

      const Vec3 localOffset(( static_cast<float>(minos[m].x) - 1.5f ) * kCellPitch,
                             ( static_cast<float>(minos[m].y) - 1.5f ) * kCellPitch,
                             0.0f);
      MeshInstance & inst = instances[poolCursor++];
      inst._Visible = true;
      inst._MaterialID = matID;
      inst._Transform = glm::translate(clusterCenter) * clusterRot * glm::translate(localOffset) * glm::scale(Vec3(0.91f));
    }
  }

  // 3. Sweep dynamic lights across the 3D showcase
  Light * pieceLight0 = ioScene.GetLight(_ActivePieceLightIdx[0]);
  if ( pieceLight0 )
  {
    pieceLight0->_Pos = Vec3(std::sin(iTime * 1.2f) * 10.0f, 15.0f, 2.5f);
    pieceLight0->_Emission = Vec3(0.2f, 0.9f, 1.0f);
    pieceLight0->_Intensity = 28.0f;
  }

  Light * flashLight0 = ioScene.GetLight(_LineClearLightIdx[0]);
  if ( flashLight0 )
  {
    flashLight0->_Pos = Vec3(std::cos(iTime * 0.9f) * 11.0f, 6.5f, 2.0f);
    flashLight0->_Emission = Vec3(0.85f, 0.35f, 1.0f);
    flashLight0->_Intensity = 22.0f;
  }

  Light * pieceLight1 = ioScene.GetLight(_ActivePieceLightIdx[1]);
  if ( pieceLight1 )
    pieceLight1->_Intensity = 0.0f;

  Light * flashLight1 = ioScene.GetLight(_LineClearLightIdx[1]);
  if ( flashLight1 )
    flashLight1->_Intensity = 0.0f;

  return 0;
}

// ----------------------------------------------------------------------------
// SyncTitleCamera
// ----------------------------------------------------------------------------
int TetrisSceneManager::SyncTitleCamera( Scene & ioScene, float iTime )
{
  Camera & camera = ioScene.GetCamera();
  const Vec3 lookAtTarget(0.0f, 9.8f, -1.5f);
  const Vec3 eyePos(
    std::sin(iTime * 0.32f) * 5.5f,
    10.5f + std::sin(iTime * 0.48f) * 1.2f,
    27.5f
  );

  camera.Initialize(eyePos, lookAtTarget, 76.0f);
  camera.SetZNearFar(0.1f, 150.0f);
  return 0;
}

}
