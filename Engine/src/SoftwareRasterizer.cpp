#if defined(_MSC_VER)
#pragma warning(disable : 4100) // unreferenced formal parameter
#endif

#include "SoftwareRasterizer.h"

#include "Scene.h"
#include "EnvMap.h"
#include "Mesh.h"
#include "MeshInstance.h"
#include "SoftwareVertexShader.h"
#include "SoftwareFragmentShader.h"
#include "SutherlandHodgman.h"
#include "JobSystem.h"
#include "PathUtils.h"

#include <chrono>
#include <string>
#include <iostream>
#include <execution>
#include <unordered_map>
#include <thread>
#include <cstring>
#include <limits>

namespace
{

double SoftwareNowSeconds()
{
  using Clock = std::chrono::steady_clock;
  static const Clock::time_point s_Start = Clock::now();
  return std::chrono::duration<double>(Clock::now() - s_Start).count();
}

} // namespace


#if defined(_WIN32) || defined(_WIN64)
static constexpr auto& policy = std::execution::par;
#else
static constexpr auto& policy = std::execution::seq;
#endif

/**
 * The vertices vector contains a lot of duplicated vertex data,
 * because many vertices are included in multiple triangles.
 * We should keep only the unique vertices and use
 * the index buffer to reuse them whenever they come up.
 * https://en.cppreference.com/w/cpp/utility/hash
 */
namespace std
{
  template <>
  struct hash<RTRT::RasterData::Vertex>
  {
    size_t operator()(RTRT::RasterData::Vertex const& iV) const
    {
      return
        ((hash<Vec3>()(iV._WorldPos))
          ^ (hash<Vec3>()(iV._Normal))
          ^ (hash<Vec2>()(iV._UV)));
    }
  };
}

namespace fs = std::filesystem;
namespace rd = RTRT::RasterData;

namespace RTRT
{

static constexpr RGBA8 S_DefaultColor(0, 0, 0, (uint8_t)255);


// ----------------------------------------------------------------------------
// ComputeTriangleUVPartials
// Compute UV partials for a triangle (v0,v1,v2 screen coords and uvs)
// ----------------------------------------------------------------------------
int ComputeTriangleUVPartials(const Vec2 & iP0,  const Vec2 & iP1,  const Vec2 & iP2,
                               const Vec2 & iUV0, const Vec2 & iUV1, const Vec2 & iUV2,
                               float & odUdx, float & odUdy, float & odVdx, float & odVdy)
{
  float x1 = iP1.x - iP0.x, y1 = iP1.y - iP0.y;
  float x2 = iP2.x - iP0.x, y2 = iP2.y - iP0.y;
  float du1 = iUV1.x - iUV0.x, dv1 = iUV1.y - iUV0.y;
  float du2 = iUV2.x - iUV0.x, dv2 = iUV2.y - iUV0.y;

  float denom = x1 * y2 - x2 * y1;
  if ( fabs(denom) >= EPSILON )
  {
    float inv = 1.0f / denom;
    odUdx = (du1 * y2 - du2 * y1) * inv;
    odUdy = (-du1 * x2 + du2 * x1) * inv;
    odVdx = (dv1 * y2 - dv2 * y1) * inv;
    odVdy = (-dv1 * x2 + dv2 * x1) * inv;
    return 0;
  }

  odUdx = odUdy = odVdx = odVdy = 0.f;
  return 1;
};

// ----------------------------------------------------------------------------
// METHODS
// ----------------------------------------------------------------------------

// ----------------------------------------------------------------------------
// CTOR
// ----------------------------------------------------------------------------
SoftwareRasterizer::SoftwareRasterizer(Scene& iScene, RenderSettings& iSettings)
  : Renderer(iScene, iSettings)
{
  UpdateRenderResolution();
  UpdateNumberOfWorkers(true);
}

// ----------------------------------------------------------------------------
// DTOR
// ----------------------------------------------------------------------------
SoftwareRasterizer::~SoftwareRasterizer()
{
  if ( _Presenter )
    _Presenter->Shutdown();
  _Presenter.reset();

  UnloadScene();
}

// ----------------------------------------------------------------------------
// SetPresenter
// ----------------------------------------------------------------------------
void SoftwareRasterizer::SetPresenter( std::unique_ptr<Render::ISoftwarePresenter> iPresenter )
{
  if ( _Presenter )
    _Presenter->Shutdown();
  _Presenter = std::move(iPresenter);
}

// ----------------------------------------------------------------------------
// GetSIMDMode
// ----------------------------------------------------------------------------
const char * SoftwareRasterizer::GetSIMDMode() const
{
  if ( !_EnableSIMD )
    return "Scalar";
#if defined(SIMD_AVX2)
  return "AVX2";
#elif defined(SIMD_ARM_NEON)
  return "NEON";
#else
  return "Scalar fallback";
#endif
}

// ----------------------------------------------------------------------------
// Initialize
// ----------------------------------------------------------------------------
int SoftwareRasterizer::Initialize()
{
  if (0 != ReloadScene())
  {
    std::cout << "SoftwareRasterizer : Failed to load scene !" << std::endl;
    return 1;
  }

  if ( !_Presenter )
    _Presenter = Render::CreateDefaultSoftwarePresenter();

  if (0 != InitializeFrameBuffers())
  {
    std::cout << "SoftwareRasterizer : Failed to initialize frame buffers !" << std::endl;
    return 1;
  }

  if ( 0 != InitializeStats() )
  {
    std::cout << "SoftwareRasterizer : Failed to initialize frame statistics !" << std::endl;
    return 1;
  }

  return 0;
}

// ----------------------------------------------------------------------------
// Initialize
// ----------------------------------------------------------------------------
int SoftwareRasterizer::UpdateNumberOfWorkers(bool iForce)
{
  if ((_NbJobs != _Settings._NbThreads) || iForce)
  {
    _NbJobs = std::min(_Settings._NbThreads, std::thread::hardware_concurrency());

    JobSystem::Get().Initialize(_NbJobs);

    _RasterTrianglesBuf.resize(_NbJobs);
    _ClippedVerticesBuf.resize(_NbJobs);

    for (unsigned int i = 0; i < _NbJobs; ++i)
    {
      _RasterTrianglesBuf[i].reserve(std::max(_Triangles.size() / _NbJobs, (size_t)1));
      _ClippedVerticesBuf[i].reserve(std::max(_Triangles.size() / _NbJobs, (size_t)1));
    }

    _Fragments.resize(_NbJobs);
    _TransparentFragments.resize(_NbJobs);
    _MaskedTestedBuf.resize(_NbJobs, 0);
    _MaskedRejectedBuf.resize(_NbJobs, 0);

    for (auto& tile : _Tiles)
    {
      tile._RasterTrisBins.resize(_NbJobs);
      for (auto& bin : tile._RasterTrisBins)
        bin.reserve(100);
    }
  }

  return 0;
}

// ----------------------------------------------------------------------------
// Update
// ----------------------------------------------------------------------------
int SoftwareRasterizer::Update()
{
  UpdateStats();
  for ( int timing = TimingInstanceRefresh; timing <= TimingColorUpload; ++timing )
  {
    if ( ( timing != TimingCopyToRenderTarget ) && ( timing != TimingCompositeScreen ) )
      _PassTimes[timing] = 0.;
  }
  _Stats._InputInstances = _Scene.GetNbMeshInstances();
  _Stats._VisibleInstances = _CachedVisibleMeshInstanceCount;
  _Stats._InputTriangles = _Triangles.size();
  _Stats._ChangedInstances = 0;
  _Stats._RefreshedVertices = 0;
  _Stats._RefreshedTriangles = 0;
  _Stats._ClippedTriangles = 0;
  _Stats._BinnedTriangles = 0;
  _Stats._DepthWinningPixels = 0;
  _Stats._CoveredPixels = 0;
  _Stats._ShadedPixels = 0;
  _Stats._TileJobs = 0;
  _Stats._CopiedBytes = 0;
  _Stats._HitBufferBytes = 0;
  _Stats._MaskedFragmentsTested = 0;
  _Stats._MaskedFragmentsRejected = 0;
  _Stats._TransparentHitsGenerated = 0;
  _Stats._TransparentHitsShaded = 0;
  _Stats._BlendHitsGenerated = 0;
  _Stats._TransmissionHitsGenerated = 0;
  _Stats._TransparentPixels = 0;
  _Stats._MaxTransparentLayers = 0;
  _Stats._TransparentHitBufferBytes = 0;
  _Stats._AverageTransparentLayers = 0.;

  const double updateStartTime = SoftwareNowSeconds();
  if (_DirtyStates & (unsigned long)DirtyState::RenderSettings)
  {
    this->ResizeRenderTarget();
    this->UpdateNumberOfWorkers();
  }

  if (_DirtyStates & (unsigned long)DirtyState::SceneEnvMap)
    this->ReloadEnvMap();

  if (_DirtyStates & (unsigned long)DirtyState::Textures)
    this->UpdateMipMaps();

  if (_DirtyStates & ( (unsigned long)DirtyState::SceneInstances | (unsigned long)DirtyState::SceneMeshData ))
  {
    const double refreshStartTime = SoftwareNowSeconds();
    _PassEnabled[TimingInstanceRefresh] = true;
    if ( CanRefreshSceneInstanceTransforms() )
    {
      const int refreshResult = _EnableIncrementalRefresh ? this->RefreshSceneInstanceTransforms() : this->RefreshAllSceneInstanceTransforms();
      if ( 0 != refreshResult )
        return 1;
    }
    else if ( 0 != this->ReloadScene() )
      return 1;
    _PassTimes[TimingInstanceRefresh] = SoftwareNowSeconds() - refreshStartTime;
  }

  this->UpdateImageBuffer();

  const double uploadStartTime = SoftwareNowSeconds();
  _PassEnabled[TimingColorUpload] = true;
  this->UpdateTextures();
  _PassTimes[TimingColorUpload] = SoftwareNowSeconds() - uploadStartTime;
  _Stats._CopiedBytes += static_cast<std::uint64_t>(_ImageBuffer._ColorBuffer.size()) * sizeof(RGBA8);

  _PassEnabled[TimingUniformUpdate] = true;
  _PassTimes[TimingUniformUpdate] = SoftwareNowSeconds() - updateStartTime
    - _PassTimes[TimingInstanceRefresh]
    - _PassTimes[TimingFrameClear]
    - _PassTimes[TimingBackground]
    - _PassTimes[TimingRenderScene]
    - _PassTimes[TimingTransparentRasterize]
    - _PassTimes[TimingTransparentFragments]
    - _PassTimes[TimingColorUpload];
  _PassTimes[TimingUniformUpdate] = std::max(0., _PassTimes[TimingUniformUpdate]);

  return 0;
}

// ----------------------------------------------------------------------------
// Done
// ----------------------------------------------------------------------------
int SoftwareRasterizer::Done()
{
  _FrameNum++;

  _NbCompleteFrames++;

  CleanStates();

  return 0;
}

// ----------------------------------------------------------------------------
// InitializeStats
// ----------------------------------------------------------------------------
int SoftwareRasterizer::InitializeStats()
{
  _PassTimes.fill(0.);
  _PassEnabled.fill(false);
  return 0;
}

// ----------------------------------------------------------------------------
// UpdateStats
// ----------------------------------------------------------------------------
int SoftwareRasterizer::UpdateStats()
{
  if ( _Presenter )
    _Presenter->UpdateTimings(_PassTimes[TimingCopyToRenderTarget], _PassTimes[TimingCompositeScreen]);
  else
  {
    _PassTimes[TimingCopyToRenderTarget] = 0.;
    _PassTimes[TimingCompositeScreen]    = 0.;
  }

  _PassEnabled.fill(false);

  return 0;
}

// ----------------------------------------------------------------------------
// GetRenderPassTimings
// ----------------------------------------------------------------------------
int SoftwareRasterizer::GetRenderPassTimings( std::vector<RenderPassTiming> & oTimings ) const
{
  oTimings.clear();
  oTimings.push_back({ "Instance transform refresh", _PassTimes[TimingInstanceRefresh], false, _PassEnabled[TimingInstanceRefresh] });
  oTimings.push_back({ "Frame / tile clear", _PassTimes[TimingFrameClear], false, _PassEnabled[TimingFrameClear] });
  oTimings.push_back({ "Environment background", _PassTimes[TimingBackground], false, _PassEnabled[TimingBackground] });
  oTimings.push_back({ "Uniform / update overhead", _PassTimes[TimingUniformUpdate], false, _PassEnabled[TimingUniformUpdate] });
  oTimings.push_back({ "Process vertices", _PassTimes[TimingProcessVertices], false, _PassEnabled[TimingProcessVertices] });
  oTimings.push_back({ "Clip triangles", _PassTimes[TimingClipTriangles], false, _PassEnabled[TimingClipTriangles] });
  oTimings.push_back({ "Rasterize", _PassTimes[TimingRasterize], false, _PassEnabled[TimingRasterize] });
  oTimings.push_back({ "Process fragments", _PassTimes[TimingProcessFragments], false, _PassEnabled[TimingProcessFragments] });
  oTimings.push_back({ "Transparent rasterize", _PassTimes[TimingTransparentRasterize], false, _PassEnabled[TimingTransparentRasterize] });
  oTimings.push_back({ "Transparent shade / composite", _PassTimes[TimingTransparentFragments], false, _PassEnabled[TimingTransparentFragments] });
  oTimings.push_back({ "Render scene", _PassTimes[TimingRenderScene], false, _PassEnabled[TimingRenderScene], true });
  oTimings.push_back({ "CPU color-buffer upload", _PassTimes[TimingColorUpload], false, _PassEnabled[TimingColorUpload] });
  oTimings.push_back({ "Copy to render target", _PassTimes[TimingCopyToRenderTarget], true, _PassEnabled[TimingCopyToRenderTarget] });
  oTimings.push_back({ "Composite / screen", _PassTimes[TimingCompositeScreen], true, _PassEnabled[TimingCompositeScreen] });
  return 0;
}

// ----------------------------------------------------------------------------
// UpdateTextures
// ----------------------------------------------------------------------------
int SoftwareRasterizer::UpdateTextures()
{
  if ( !_Presenter || ( RenderWidth() <= 0 ) || ( RenderHeight() <= 0 ) || _ImageBuffer._ColorBuffer.empty() )
    return 0;

  const size_t expectedSize = static_cast<size_t>(RenderWidth()) * static_cast<size_t>(RenderHeight());
  if ( _ImageBuffer._ColorBuffer.size() < expectedSize )
    return 1;

  return _Presenter->UploadColorBuffer(_ImageBuffer._ColorBuffer.data(), RenderWidth(), RenderHeight(), _EnablePBOUpload);
}

// ----------------------------------------------------------------------------
// UpdateImageBuffer
// ----------------------------------------------------------------------------
int SoftwareRasterizer::UpdateImageBuffer()
{
  int width = _Settings._RenderResolution.x;
  int height = _Settings._RenderResolution.y;
  float ratio = width / float(height);

  float zNear, zFar = 1.f;
  if (_Settings._WBuffer)
    _Scene.GetCamera().GetZNearFar(zNear, zFar);
  const double clearStartTime = SoftwareNowSeconds();
  _PassEnabled[TimingFrameClear] = true;
  std::fill(policy, _ImageBuffer._DepthBuffer.begin(), _ImageBuffer._DepthBuffer.end(), zFar);

  float top, right;
  Mat4x4 P;
  _Scene.GetCamera().ComputeProjMatrix(ratio, P, &top, &right);

  float bgTop, bgRight;
  Mat4x4 dummyM;
  _Scene.GetCamera().ComputePerspectiveProjMatrix(ratio, dummyM, &bgTop, &bgRight);

  ResetTiles();
  _PassTimes[TimingFrameClear] = SoftwareNowSeconds() - clearStartTime;

  const bool directColorWrites = TiledRendering() && _EnableCompactHits && _EnableDirectColorWrites;
  if ( !directColorWrites )
  {
    const double backgroundStartTime = SoftwareNowSeconds();
    _PassEnabled[TimingBackground] = true;
    RenderBackground(bgTop, bgRight);
    _PassTimes[TimingBackground] = SoftwareNowSeconds() - backgroundStartTime;
  }

  RenderScene();

  if ( directColorWrites )
  {
    const double backgroundStartTime = SoftwareNowSeconds();
    _PassEnabled[TimingBackground] = true;
    RenderUncoveredBackground(bgTop, bgRight);
    _PassTimes[TimingBackground] = SoftwareNowSeconds() - backgroundStartTime;
  }

  if ( _Settings._Transparency )
  {
    _PassEnabled[TimingTransparentRasterize] = true;
    const double transparentRasterStart = SoftwareNowSeconds();
    RasterizeTransparent();
    _PassTimes[TimingTransparentRasterize] = SoftwareNowSeconds() - transparentRasterStart;

    _PassEnabled[TimingTransparentFragments] = true;
    const double transparentShadeStart = SoftwareNowSeconds();
    ProcessTransparentFragments();
    _PassTimes[TimingTransparentFragments] = SoftwareNowSeconds() - transparentShadeStart;
  }
  else
  {
    _PassEnabled[TimingTransparentRasterize] = false;
    _PassEnabled[TimingTransparentFragments] = false;
    _PassTimes[TimingTransparentRasterize] = 0.;
    _PassTimes[TimingTransparentFragments] = 0.;
  }

  if ( _Settings._ShowLights && ( _Scene.GetNbLights() > 0 ) )
    RenderVisibleLights();

  return 0;
}

// ----------------------------------------------------------------------------
// RenderToTexture
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RenderToTexture()
{
  _PassEnabled[TimingCopyToRenderTarget] = true;
  if ( !_Presenter )
    return 0;
  return _Presenter->PresentToTexture(RenderWidth(), RenderHeight());
}

// ----------------------------------------------------------------------------
// RenderToScreen
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RenderToScreen()
{
  _PassEnabled[TimingCompositeScreen] = true;
  if ( !_Presenter )
    return 0;
  return _Presenter->PresentToScreen(_Settings);
}

// ----------------------------------------------------------------------------
// ReadbackFinalColor
// ----------------------------------------------------------------------------
int SoftwareRasterizer::ReadbackFinalColor( RenderImage & oImage )
{
  if ( ( RenderWidth() <= 0 ) || ( RenderHeight() <= 0 ) )
    return 1;

  oImage._Width = RenderWidth();
  oImage._Height = RenderHeight();
  const size_t pixelCount = (size_t)oImage._Width * (size_t)oImage._Height;
  if ( _ImageBuffer._ColorBuffer.size() < pixelCount )
    return 1;

  oImage._Pixels.resize((size_t)oImage._Width * (size_t)oImage._Height * 4u);

  for ( int y = 0; y < oImage._Height; ++y )
  {
    const int sourceY = oImage._Height - 1 - y;
    for ( int x = 0; x < oImage._Width; ++x )
    {
      const RGBA8 & color = _ImageBuffer._ColorBuffer[(size_t)sourceY * (size_t)oImage._Width + (size_t)x];
      const size_t pixelIndex = ((size_t)y * (size_t)oImage._Width + (size_t)x) * 4u;
      oImage._Pixels[pixelIndex + 0] = color._R / 255.f;
      oImage._Pixels[pixelIndex + 1] = color._G / 255.f;
      oImage._Pixels[pixelIndex + 2] = color._B / 255.f;
      oImage._Pixels[pixelIndex + 3] = color._A / 255.f;
    }
  }

  return 0;
}

// ----------------------------------------------------------------------------
// RenderToFile
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RenderToFile(const fs::path& iFilePath)
{
  if ( !_Presenter )
    return 1;
  return _Presenter->RenderToFile(iFilePath, _ImageBuffer._ColorBuffer.data(), RenderWidth(), RenderHeight(), _Settings);
}

// ----------------------------------------------------------------------------
// UpdateRenderResolution
// ----------------------------------------------------------------------------
int SoftwareRasterizer::UpdateRenderResolution()
{
  const Vec2i baseRes = ( _Settings._CustomRenderResolution.x > 0 && _Settings._CustomRenderResolution.y > 0 )
                        ? _Settings._CustomRenderResolution
                        : _Settings._WindowResolution;
  _Settings._RenderResolution.x = int(baseRes.x * RenderScale());
  _Settings._RenderResolution.y = int(baseRes.y * RenderScale());

  _ImageBuffer._ColorBuffer.resize(RenderWidth() * RenderHeight());
  _ImageBuffer._DepthBuffer.resize(RenderWidth() * RenderHeight());

  ResizeTileMap();

  return 0;
}

// ----------------------------------------------------------------------------
// ResizeRenderTarget
// ----------------------------------------------------------------------------
int SoftwareRasterizer::ResizeRenderTarget()
{
  UpdateRenderResolution();

  if ( _Presenter )
    return _Presenter->Resize(RenderWidth(), RenderHeight());

  return 0;
}

// ----------------------------------------------------------------------------
// InitializeFrameBuffers
// ----------------------------------------------------------------------------
int SoftwareRasterizer::InitializeFrameBuffers()
{
  UpdateRenderResolution();

  if ( _Presenter )
    return _Presenter->Initialize(RenderWidth(), RenderHeight());

  return 0;
}

// ----------------------------------------------------------------------------
// UnloadScene
// ----------------------------------------------------------------------------
int SoftwareRasterizer::UnloadScene()
{
  _FrameNum = 0;

  _CachedMeshInstanceCount = 0;
  _VertexBuffer.clear();
  _VertexSources.clear();
  _Triangles.clear();
  _InstanceRanges.clear();
  _ProjVerticesBuf.clear();
  for ( auto & clippedVertices : _ClippedVerticesBuf )
    clippedVertices.clear();
  for ( auto & rasterTriangles : _RasterTrianglesBuf )
    rasterTriangles.clear();
  for ( auto & fragments : _Fragments )
    fragments.clear();
  for ( auto & fragments : _TransparentFragments )
    fragments.clear();
  for ( auto & tile : _Tiles )
  {
    for ( auto & bin : tile._RasterTrisBins )
      bin.clear();
  }

  return 0;
}

// ----------------------------------------------------------------------------
// ReloadScene
// ----------------------------------------------------------------------------
int SoftwareRasterizer::ReloadScene()
{
  UnloadScene();

  const std::vector<MeshInstance> & meshInstances = _Scene.GetMeshInstances();
  const std::vector<Mesh*>        & meshes        = _Scene.GetMeshes();

  _CachedMeshInstanceCount = static_cast<int>(meshInstances.size());
  _CachedVisibleMeshInstanceCount = 0;
  _InstanceRanges.resize(meshInstances.size());
  _Stats._InputInstances = meshInstances.size();

  size_t totalVertices = 0;
  size_t totalTriangles = 0;
  for ( const MeshInstance & meshInst : meshInstances )
  {
    if ( ( meshInst._MeshID < 0 ) || ( meshInst._MeshID >= static_cast<int>(meshes.size()) ) )
      continue;
    Mesh * curMesh = meshes[meshInst._MeshID];
    if ( !curMesh || !curMesh -> GetNbFaces() )
      continue;
    totalVertices  += curMesh -> GetVertices().size();
    totalTriangles += curMesh -> GetIndices().size() / 3;
  }
  _VertexBuffer.reserve(totalVertices);
  _VertexSources.reserve(totalVertices);
  _Triangles.reserve(totalTriangles);

  for ( int instID = 0; instID < static_cast<int>(meshInstances.size()); ++instID )
  {
    if ( meshInstances[instID]._Visible )
      _CachedVisibleMeshInstanceCount++;
    CompileInstanceGeometry(instID, _VertexBuffer, _VertexSources, _Triangles, _InstanceRanges[instID]);
  }

  _Stats._VisibleInstances = _CachedVisibleMeshInstanceCount;
  _Stats._InputTriangles = _Triangles.size();
  _Stats._TransformedVertices = _VertexBuffer.size();
  _TriangleVisible.assign(_Triangles.size(), 1);

  this -> UpdateMipMaps();
  return 0;
}

// ----------------------------------------------------------------------------
// CompileInstanceGeometry
// ----------------------------------------------------------------------------
void SoftwareRasterizer::CompileInstanceGeometry( int iInstID,
                                                  std::vector<rd::Vertex> & ioVertexBuffer,
                                                  std::vector<RasterSourceVertex> & ioVertexSources,
                                                  std::vector<rd::Triangle> & ioTriangles,
                                                  CompiledInstanceRange & oRange )
{
  const std::vector<MeshInstance> & meshInstances = _Scene.GetMeshInstances();
  const std::vector<Mesh*>        & meshes        = _Scene.GetMeshes();

  {
    const int instID = iInstID;
    const MeshInstance & meshInst = meshInstances[instID];
    CompiledInstanceRange & instanceRange = oRange;
    instanceRange._MeshID = meshInst._MeshID;
    instanceRange._MaterialID = meshInst._MaterialID;
    instanceRange._Visible = meshInst._Visible;
    instanceRange._Transform = meshInst._Transform;
    instanceRange._VertexStart = static_cast<int>(ioVertexBuffer.size());
    instanceRange._TriangleStart = static_cast<int>(ioTriangles.size());
    instanceRange._VertexCount = 0;
    instanceRange._TriangleCount = 0;

    if ( ( meshInst._MeshID < 0 ) || ( meshInst._MeshID >= static_cast<int>(meshes.size()) ) )
      return;

    Mesh * curMesh = meshes[meshInst._MeshID];
    if ( !curMesh || !curMesh -> GetNbFaces() )
      return;

    const std::vector<Vec3>  & curVertices = curMesh -> GetVertices();
    const std::vector<Vec3>  & curNormals  = curMesh -> GetNormals();
    const std::vector<Vec2>  & curUVs      = curMesh -> GetUVs();
    const std::vector<Vec3i> & curIndices  = curMesh -> GetIndices();
    const Mat4x4 trInvTransfo = glm::transpose(glm::inverse(meshInst._Transform));

    std::unordered_map<rd::Vertex, int> VertexIDs;
    VertexIDs.reserve(curVertices.size());

    const int nbTris = static_cast<int>(curIndices.size() / 3);
    for ( int i = 0; i < nbTris; ++i )
    {
      rd::Triangle tri;

      Vec3i Index[3];
      Index[0] = curIndices[i * 3];
      Index[1] = curIndices[i * 3 + 1];
      Index[2] = curIndices[i * 3 + 2];

      rd::Vertex Vert[3];
      for ( int j = 0; j < 3; ++j )
      {
        Vec4 transformedVtx = meshInst._Transform * Vec4(curVertices[Index[j].x], 1.f);
        Vert[j]._WorldPos = Vec3(transformedVtx);

        if ( ( Index[j].z >= 0 ) && ( Index[j].z < static_cast<int>(curUVs.size()) ) )
          Vert[j]._UV = curUVs[Index[j].z];
        else
          Vert[j]._UV = Vec2(0.f);

        Vert[j]._Normal = Vec3(0.f);
      }

      const Vec3 vec1(Vert[1]._WorldPos - Vert[0]._WorldPos);
      const Vec3 vec2(Vert[2]._WorldPos - Vert[0]._WorldPos);
      tri._Normal = glm::normalize(glm::cross(vec1, vec2));

      for ( int j = 0; j < 3; ++j )
      {
        if ( ( Index[j].y >= 0 ) && ( Index[j].y < static_cast<int>(curNormals.size()) ) )
        {
          Vec4 transformedNormal = trInvTransfo * Vec4(curNormals[Index[j].y], 0.f);
          Vert[j]._Normal = glm::normalize(Vec3(transformedNormal));
        }
        else
          Vert[j]._Normal = tri._Normal;
      }

      tri._MatID = meshInst._MaterialID;

      for ( int j = 0; j < 3; ++j )
      {
        const int nextIdx = static_cast<int>(ioVertexBuffer.size());
        auto [it, inserted] = VertexIDs.emplace(Vert[j], nextIdx);
        if ( inserted )
        {
          ioVertexBuffer.push_back(Vert[j]);

          RasterSourceVertex sourceVertex;
          sourceVertex._MeshInstanceID = instID;
          sourceVertex._MeshID = meshInst._MeshID;
          sourceVertex._VertexID = Index[j].x;
          sourceVertex._NormalID = Index[j].y;
          ioVertexSources.push_back(sourceVertex);
        }

        tri._Indices[j] = it -> second;
      }

      ioTriangles.push_back(tri);
    }

    instanceRange._VertexCount = static_cast<int>(ioVertexBuffer.size()) - instanceRange._VertexStart;
    instanceRange._TriangleCount = static_cast<int>(ioTriangles.size()) - instanceRange._TriangleStart;
    UpdateInstanceBounds(instanceRange);
  }
}

// ----------------------------------------------------------------------------
// RecompileSwappedInstanceMeshes
// Splices freshly compiled geometry for instances whose mesh changed (LOD
// switch, per-entity skinned copies) while reusing every other slice as-is.
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RecompileSwappedInstanceMeshes()
{
  const std::vector<MeshInstance> & meshInstances = _Scene.GetMeshInstances();

  bool anySwap = false;
  for ( int instID = 0; instID < static_cast<int>(_InstanceRanges.size()); ++instID )
  {
    if ( _InstanceRanges[instID]._MeshID != meshInstances[instID]._MeshID )
    {
      anySwap = true;
      break;
    }
  }
  if ( !anySwap )
    return 0;

  std::vector<rd::Vertex>         newVertexBuffer;
  std::vector<RasterSourceVertex> newVertexSources;
  std::vector<rd::Triangle>       newTriangles;
  newVertexBuffer.reserve(_VertexBuffer.size());
  newVertexSources.reserve(_VertexSources.size());
  newTriangles.reserve(_Triangles.size());

  for ( int instID = 0; instID < static_cast<int>(_InstanceRanges.size()); ++instID )
  {
    CompiledInstanceRange & range = _InstanceRanges[instID];
    if ( range._MeshID != meshInstances[instID]._MeshID )
    {
      CompileInstanceGeometry(instID, newVertexBuffer, newVertexSources, newTriangles, range);
      continue;
    }

    const int newVtxStart = static_cast<int>(newVertexBuffer.size());
    const int newTriStart = static_cast<int>(newTriangles.size());
    const int vtxShift    = newVtxStart - range._VertexStart;

    newVertexBuffer.insert(newVertexBuffer.end(), _VertexBuffer.begin() + range._VertexStart, _VertexBuffer.begin() + range._VertexStart + range._VertexCount);
    newVertexSources.insert(newVertexSources.end(), _VertexSources.begin() + range._VertexStart, _VertexSources.begin() + range._VertexStart + range._VertexCount);
    for ( int i = range._TriangleStart; i < range._TriangleStart + range._TriangleCount; ++i )
    {
      rd::Triangle tri = _Triangles[i];
      tri._Indices[0] += vtxShift;
      tri._Indices[1] += vtxShift;
      tri._Indices[2] += vtxShift;
      newTriangles.push_back(tri);
    }

    range._VertexStart   = newVtxStart;
    range._TriangleStart = newTriStart;
  }

  _VertexBuffer.swap(newVertexBuffer);
  _VertexSources.swap(newVertexSources);
  _Triangles.swap(newTriangles);

  _Stats._InputTriangles = _Triangles.size();
  _Stats._TransformedVertices = _VertexBuffer.size();
  _TriangleVisible.assign(_Triangles.size(), 1);
  return 0;
}

// ----------------------------------------------------------------------------
// CanRefreshSceneInstanceTransforms
// ----------------------------------------------------------------------------
bool SoftwareRasterizer::CanRefreshSceneInstanceTransforms() const
{
  if ( _VertexSources.size() != _VertexBuffer.size() )
    return false;

  if ( _CachedMeshInstanceCount != _Scene.GetNbMeshInstances() )
    return false;

  if ( _InstanceRanges.size() != static_cast<size_t>(_CachedMeshInstanceCount) )
    return false;

  const std::vector<MeshInstance> & meshInstances = _Scene.GetMeshInstances();
  const std::vector<Mesh*>        & meshes        = _Scene.GetMeshes();

  for ( int instID = 0; instID < static_cast<int>(meshInstances.size()); ++instID )
  {
    const MeshInstance & meshInst = meshInstances[instID];
    const CompiledInstanceRange & instanceRange = _InstanceRanges[instID];
    if ( ( meshInst._MeshID < 0 ) || ( meshInst._MeshID >= static_cast<int>(meshes.size()) ) )
      return false;
    Mesh * curMesh = meshes[meshInst._MeshID];
    if ( !curMesh )
      return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// RefreshSceneInstanceTransforms
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RefreshSceneInstanceTransforms()
{
  RecompileSwappedInstanceMeshes();

  const std::vector<MeshInstance> & meshInstances = _Scene.GetMeshInstances();
  const std::vector<Mesh*>        & meshes        = _Scene.GetMeshes();

  _Stats._ChangedInstances = 0;
  _Stats._RefreshedVertices = 0;
  _Stats._RefreshedTriangles = 0;

  for ( int instID = 0; instID < static_cast<int>(_InstanceRanges.size()); ++instID )
  {
    CompiledInstanceRange & instanceRange = _InstanceRanges[instID];
    const MeshInstance & meshInst = meshInstances[instID];
    Mesh * curMesh = meshes[meshInst._MeshID];
    const bool transformChanged = 0 != std::memcmp(&instanceRange._Transform, &meshInst._Transform, sizeof(Mat4x4));
    const bool meshDeformed = ( ( _DirtyStates & (unsigned long)DirtyState::SceneMeshData ) != 0 ) && curMesh && curMesh -> IsDynamic();
    const bool geometryChanged = transformChanged || meshDeformed;
    const bool materialChanged = instanceRange._MaterialID != meshInst._MaterialID;
    const bool visibilityChanged = instanceRange._Visible != meshInst._Visible;
    if ( !geometryChanged && !materialChanged && !visibilityChanged )
      continue;

    _Stats._ChangedInstances++;

    const std::vector<Vec3> & vertices = curMesh -> GetVertices();
    const std::vector<Vec3> & normals = curMesh -> GetNormals();
    const Mat4x4 trInvTransfo = geometryChanged ? glm::transpose(glm::inverse(meshInst._Transform)) : Mat4x4(1.f);

    if ( geometryChanged )
    {
      for ( int i = instanceRange._VertexStart; i < instanceRange._VertexStart + instanceRange._VertexCount; ++i )
      {
        const RasterSourceVertex & sourceVertex = _VertexSources[i];
        Vec4 transformedVtx = meshInst._Transform * Vec4(vertices[sourceVertex._VertexID], 1.f);
        _VertexBuffer[i]._WorldPos = Vec3(transformedVtx);
        if ( ( sourceVertex._NormalID >= 0 ) && ( sourceVertex._NormalID < static_cast<int>(normals.size()) ) )
        {
          Vec4 transformedNormal = trInvTransfo * Vec4(normals[sourceVertex._NormalID], 0.f);
          _VertexBuffer[i]._Normal = glm::normalize(Vec3(transformedNormal));
        }
      }
      _Stats._RefreshedVertices += instanceRange._VertexCount;
    }

    for ( int i = instanceRange._TriangleStart; i < instanceRange._TriangleStart + instanceRange._TriangleCount; ++i )
    {
      RasterData::Triangle & tri = _Triangles[i];
      if ( geometryChanged )
      {
        const Vec3 & p0 = _VertexBuffer[tri._Indices[0]]._WorldPos;
        const Vec3 & p1 = _VertexBuffer[tri._Indices[1]]._WorldPos;
        const Vec3 & p2 = _VertexBuffer[tri._Indices[2]]._WorldPos;
        tri._Normal = glm::normalize(glm::cross(p1 - p0, p2 - p0));
      }
      if ( materialChanged )
        tri._MatID = meshInst._MaterialID;
    }
    _Stats._RefreshedTriangles += instanceRange._TriangleCount;
    instanceRange._Visible = meshInst._Visible;
    instanceRange._Transform = meshInst._Transform;
    instanceRange._MaterialID = meshInst._MaterialID;
    if ( geometryChanged )
      UpdateInstanceBounds(instanceRange);
  }

  _CachedVisibleMeshInstanceCount = 0;
  for ( const CompiledInstanceRange & instanceRange : _InstanceRanges )
  {
    if ( instanceRange._Visible )
      _CachedVisibleMeshInstanceCount++;
  }

  _FrameNum = 0;

  return 0;
}

// ----------------------------------------------------------------------------
// RefreshAllSceneInstanceTransforms
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RefreshAllSceneInstanceTransforms()
{
  RecompileSwappedInstanceMeshes();
  const std::vector<MeshInstance> & meshInstances = _Scene.GetMeshInstances();
  const std::vector<Mesh*> & meshes = _Scene.GetMeshes();
  _Stats._ChangedInstances = _CachedVisibleMeshInstanceCount;
  _Stats._RefreshedVertices = _VertexBuffer.size();
  _Stats._RefreshedTriangles = _Triangles.size();

  for ( int i = 0; i < static_cast<int>(_VertexBuffer.size()); ++i )
  {
    const RasterSourceVertex & sourceVertex = _VertexSources[i];
    const MeshInstance & meshInst = meshInstances[sourceVertex._MeshInstanceID];
    Mesh * mesh = meshes[sourceVertex._MeshID];
    const std::vector<Vec3> & vertices = mesh -> GetVertices();
    const std::vector<Vec3> & normals = mesh -> GetNormals();
    _VertexBuffer[i]._WorldPos = Vec3(meshInst._Transform * Vec4(vertices[sourceVertex._VertexID], 1.f));
    if ( sourceVertex._NormalID >= 0 && sourceVertex._NormalID < static_cast<int>(normals.size()) )
    {
      const Mat4x4 inverseTranspose = glm::transpose(glm::inverse(meshInst._Transform));
      _VertexBuffer[i]._Normal = glm::normalize(Vec3(inverseTranspose * Vec4(normals[sourceVertex._NormalID], 0.f)));
    }
  }

  for ( RasterData::Triangle & triangle : _Triangles )
  {
    const Vec3 & p0 = _VertexBuffer[triangle._Indices[0]]._WorldPos;
    const Vec3 & p1 = _VertexBuffer[triangle._Indices[1]]._WorldPos;
    const Vec3 & p2 = _VertexBuffer[triangle._Indices[2]]._WorldPos;
    triangle._Normal = glm::normalize(glm::cross(p1 - p0, p2 - p0));
  }
  for ( int instanceID = 0; instanceID < static_cast<int>(_InstanceRanges.size()); ++instanceID )
  {
    CompiledInstanceRange & range = _InstanceRanges[instanceID];
    range._Visible = meshInstances[instanceID]._Visible;
    range._Transform = meshInstances[instanceID]._Transform;
    range._MaterialID = meshInstances[instanceID]._MaterialID;
    UpdateInstanceBounds(range);
  }
  _CachedVisibleMeshInstanceCount = 0;
  for ( const CompiledInstanceRange & range : _InstanceRanges )
  {
    if ( range._Visible )
      _CachedVisibleMeshInstanceCount++;
  }
  _FrameNum = 0;
  return 0;
}

// ----------------------------------------------------------------------------
// UpdateInstanceBounds
// ----------------------------------------------------------------------------
void SoftwareRasterizer::UpdateInstanceBounds( CompiledInstanceRange & ioRange )
{
  ioRange._WorldBounds = AABB<Vec3>();
  for ( int i = ioRange._VertexStart; i < ioRange._VertexStart + ioRange._VertexCount; ++i )
    ioRange._WorldBounds.Insert(_VertexBuffer[i]._WorldPos);
}

// ----------------------------------------------------------------------------
// IsInstanceVisible
// ----------------------------------------------------------------------------
bool SoftwareRasterizer::IsInstanceVisible( const CompiledInstanceRange & iRange, const Mat4x4 & iViewProjection ) const
{
  if ( !_EnableFrustumCulling || !iRange._Visible || !iRange._VertexCount )
    return iRange._Visible;
  if ( !std::isfinite(iRange._WorldBounds._Low.x) || !std::isfinite(iRange._WorldBounds._High.x) )
    return true;

  Vec3 corners[8];
  iRange._WorldBounds.Corners(corners);
  bool outside[6] = { true, true, true, true, true, true };
  for ( const Vec3 & corner : corners )
  {
    const Vec4 clip = iViewProjection * Vec4(corner, 1.f);
    outside[0] = outside[0] && ( clip.x < -clip.w );
    outside[1] = outside[1] && ( clip.x >  clip.w );
    outside[2] = outside[2] && ( clip.y < -clip.w );
    outside[3] = outside[3] && ( clip.y >  clip.w );
    outside[4] = outside[4] && ( clip.z < -clip.w );
    outside[5] = outside[5] && ( clip.z >  clip.w );
  }
  for ( bool planeOutside : outside )
  {
    if ( planeOutside )
      return false;
  }
  return true;
}

// ----------------------------------------------------------------------------
// UpdateMipMaps
// ----------------------------------------------------------------------------
void SoftwareRasterizer::UpdateMipMaps()
{
  const auto & textures = _Scene.GetTextures();
  for (auto * tex : textures)
  {
    if ( tex )
    {
      if ( _Settings._GenerateMipMaps )
        tex -> GenerateMipMaps();
      else
        tex -> ClearMipMaps();
    }
  }
}

// ----------------------------------------------------------------------------
// SetGenerateMipMaps
// ----------------------------------------------------------------------------
void SoftwareRasterizer::SetGenerateMipMaps(bool iGenerate)
{
  if (_Settings._GenerateMipMaps == iGenerate)
    return;

  _Settings._GenerateMipMaps = iGenerate;

  this -> UpdateMipMaps();
}

// ----------------------------------------------------------------------------
// ResizeTileMap
// ----------------------------------------------------------------------------
void SoftwareRasterizer::ResizeTileMap()
{
  _TileCountX = (RenderWidth() + _TileSize - 1) / _TileSize;
  _TileCountY = (RenderHeight() + _TileSize - 1) / _TileSize;
  _Tiles.resize(_TileCountX * _TileCountY);

  for (int ty = 0; ty < _TileCountY; ++ty)
  {
    for (int tx = 0; tx < _TileCountX; ++tx)
    {
      int tileIndex = ty * _TileCountX + tx;
      rd::Tile& curTile = _Tiles[tileIndex];

      curTile._X = tx * _TileSize;
      curTile._Y = ty * _TileSize;
      curTile._Width = std::min(static_cast<int>(_TileSize), RenderWidth() - curTile._X);
      curTile._Height = std::min(static_cast<int>(_TileSize), RenderHeight() - curTile._Y);

      curTile._LocalFB._ColorBuffer.resize(curTile._Width * curTile._Height);
      curTile._LocalFB._DepthBuffer.resize(curTile._Width * curTile._Height);

      curTile._Fragments.clear();
      curTile._Fragments.resize(curTile._Width * curTile._Height);
      for ( int y = 0; y < curTile._Height; ++y )
      {
        for ( int x = 0; x < curTile._Width; ++x )
        {
          int pixelIndex = y * curTile._Width + x;
          curTile._Fragments[pixelIndex]._PixelCoords = Vec2i(curTile._X + x, curTile._Y + y);
        }
      }

      curTile._CoveredPixels.clear();
      curTile._CoveredPixels.resize(curTile._Width * curTile._Height);
      std::fill(policy, curTile._CoveredPixels.begin(), curTile._CoveredPixels.end(), false);

      curTile._CompactHits.clear();
      curTile._CompactHits.resize(curTile._Width * curTile._Height);
      curTile._CompactHitGenerations.assign(curTile._Width * curTile._Height, 0);
      curTile._CoveredIndices.clear();
      curTile._CoveredIndices.reserve(curTile._Width * curTile._Height);
      curTile._TransparentHits.clear();
      curTile._TransparentHits.reserve(curTile._Width * curTile._Height / 4);
      curTile._CompactGeneration = 1;

      if (_NbJobs)
        curTile._RasterTrisBins.resize(_NbJobs);
    }
  }
}

// ----------------------------------------------------------------------------
// SetTileSize
// ----------------------------------------------------------------------------
int SoftwareRasterizer::SetTileSize( unsigned int iTileSize )
{
  if ( !iTileSize || ( iTileSize % 8 ) != 0 ) // Must be a multiple of 8
    return 1;

  _TileSize = iTileSize;

  ResizeTileMap();

  return 0;
}

// ----------------------------------------------------------------------------
// ResetTiles
// ----------------------------------------------------------------------------
void SoftwareRasterizer::ResetTiles()
{
  if (!TiledRendering())
    return;

  for (auto& tile : _Tiles)
  {
    tile._BinnedTriangles = 0;
    tile._DepthWins = 0;
    tile._CoveredCount = 0;
    tile._ShadedCount = 0;
    tile._MaskedTested = 0;
    tile._MaskedRejected = 0;
    tile._TransparentShaded = 0;
    tile._TransparentHits.clear();
    for (auto& bin : tile._RasterTrisBins)
    {
      bin.clear();
      //bin.reserve(100);
    }

    //tile._Fragments.clear();
    //tile._Fragments.reserve(tile._Width * tile._Height);

    if ( _EnableCompactHits )
    {
      ++tile._CompactGeneration;
      if ( 0 == tile._CompactGeneration )
      {
        std::fill(policy, tile._CompactHitGenerations.begin(), tile._CompactHitGenerations.end(), 0);
        tile._CompactGeneration = 1;
      }
      tile._CoveredIndices.clear();
    }
    else
      std::fill(policy, tile._CoveredPixels.begin(), tile._CoveredPixels.end(), false);

    if ( !_EnableDirectColorWrites || !_EnableCompactHits )
      std::fill(policy, tile._LocalFB._ColorBuffer.begin(), tile._LocalFB._ColorBuffer.end(), S_DefaultColor);
    std::fill(policy, tile._LocalFB._DepthBuffer.begin(), tile._LocalFB._DepthBuffer.end(), MAX_FLOAT);
  }

  _Stats._HitBufferBytes = 0;
  for ( const auto & tile : _Tiles )
  {
    _Stats._HitBufferBytes += _EnableCompactHits
      ? tile._CompactHits.size() * sizeof(rd::CompactHit) +
        tile._CompactHitGenerations.size() * sizeof(unsigned int) +
        tile._CoveredIndices.capacity() * sizeof(unsigned int)
      : tile._Fragments.size() * sizeof(rd::Fragment) + tile._CoveredPixels.size() / 8;
  }
}

//-----------------------------------------------------------------------------
// CopyTileToMainBuffer
//-----------------------------------------------------------------------------
void SoftwareRasterizer::CopyTileToMainBuffer(const RasterData::Tile& iTile)
{
  if (_EnableSIMD)
  {
#if defined(SIMD_AVX2)
    CopyTileToMainBuffer8x(iTile);
#elif defined(SIMD_ARM_NEON)
    CopyTileToMainBuffer4x(iTile);
#else
    CopyTileToMainBuffer1x(iTile);
#endif
  }
  else
  {
    CopyTileToMainBuffer1x(iTile);
  }
}

//-----------------------------------------------------------------------------
// CopyTileToMainBuffer1x
//-----------------------------------------------------------------------------
void SoftwareRasterizer::CopyTileToMainBuffer1x(const RasterData::Tile& iTile)
{
  for (int y = 0; y < iTile._Height; ++y)
  {
    const int globalY = iTile._Y + y;
    const int localRowStart = y * iTile._Width;
    const int globalRowStart = globalY * RenderWidth() + iTile._X;

    memcpy(
      &_ImageBuffer._ColorBuffer[globalRowStart],
      &iTile._LocalFB._ColorBuffer[localRowStart],
      iTile._Width * sizeof(RGBA8)
    );
  }
}

#ifdef SIMD_ARM_NEON
//-----------------------------------------------------------------------------
// CopyTileToMainBuffer4x
//-----------------------------------------------------------------------------
void SoftwareRasterizer::CopyTileToMainBuffer4x(const RasterData::Tile& iTile)
{
  for (int y = 0; y < iTile._Height; ++y)
  {
    const int globalY = iTile._Y + y;
    const int localRowStart = y * iTile._Width;
    const int globalRowStart = globalY * RenderWidth() + iTile._X;

    int x = 0;
    for (; x + 4 <= iTile._Width; x += 4)
    {
      uint32x4_t colors = vld1q_u32((uint32_t*)&iTile._LocalFB._ColorBuffer[localRowStart + x]);
      //float32x4_t depths = vld1q_dup_f32(&iTile._LocalFB._DepthBuffer[localRowStart + x]);

      vst1q_u32((uint32_t*)&_ImageBuffer._ColorBuffer[globalRowStart + x], colors);
      //vst1q_f32(&_ImageBuffer._DepthBuffer[globalRowStart + x], depths);
    }

    for (; x < iTile._Width; ++x)
    {
      _ImageBuffer._ColorBuffer[globalRowStart + x] = iTile._LocalFB._ColorBuffer[localRowStart + x];
      //_ImageBuffer._DepthBuffer[globalRowStart + x] = iTile._LocalFB._DepthBuffer[localRowStart + x];
    }
  }
}
#endif

#ifdef SIMD_AVX2
//-----------------------------------------------------------------------------
// CopyTileToMainBuffer8x
//-----------------------------------------------------------------------------
void SoftwareRasterizer::CopyTileToMainBuffer8x(const RasterData::Tile& iTile)
{
  for (int y = 0; y < iTile._Height; ++y)
  {
    const int globalY = iTile._Y + y;
    const int localRowStart = y * iTile._Width;
    const int globalRowStart = globalY * RenderWidth() + iTile._X;

    int x = 0;
    for (; x + 8 <= iTile._Width; x += 8)
    {
      __m256i colors = _mm256_load_si256((__m256i*) & iTile._LocalFB._ColorBuffer[localRowStart + x]);
      //__m256 depths = _mm256_load_ps(&iTile._LocalFB._DepthBuffer[localRowStart + x]);

      _mm256_storeu_si256((__m256i*) & _ImageBuffer._ColorBuffer[globalRowStart + x], colors);
      //_mm256_storeu_ps(&_ImageBuffer._DepthBuffer[globalRowStart + x], depths);
    }

    for (; x < iTile._Width; ++x)
    {
      _ImageBuffer._ColorBuffer[globalRowStart + x] = iTile._LocalFB._ColorBuffer[localRowStart + x];
      //_ImageBuffer._DepthBuffer[globalRowStart + x] = iTile._LocalFB._DepthBuffer[localRowStart + x];
    }
  }
}
#endif

// ----------------------------------------------------------------------------
// ReloadEnvMap
// ----------------------------------------------------------------------------
int SoftwareRasterizer::ReloadEnvMap()
{
  if ( !_Scene.GetEnvMap().IsInitialized() )
    _Settings._EnableSkybox = false;

  return 0;
}

// ----------------------------------------------------------------------------
// SampleEnvMap
// ----------------------------------------------------------------------------
Vec4 SoftwareRasterizer::SampleEnvMap(const Vec3& iDir)
{
  if ( _Settings._SkyAtmosphere.IsAtmosphereActive() )
  {
    Vec3 sky = EvaluateCpuAnalyticalSky(_Settings._SkyAtmosphere, iDir, true);
    if ( _Settings._ToneMapping )
    {
      sky *= std::max(_Settings._Exposure, 0.01f);
      sky = sky / ( Vec3(1.f) + sky );
      const float invGamma = 1.f / std::max(_Settings._Gamma, 1.f);
      sky = Vec3(std::pow(std::max(sky.x, 0.f), invGamma),
                 std::pow(std::max(sky.y, 0.f), invGamma),
                 std::pow(std::max(sky.z, 0.f), invGamma));
    }
    return Vec4(glm::clamp(sky, 0.f, 1.f), 1.f);
  }

  if ((_Scene.GetEnvMap().IsInitialized()))
  {
    float theta = std::asin(iDir.y);
    float phi = std::atan2(iDir.z, iDir.x);
    Vec2 uv = Vec2(.5f + phi * M_1_PI * .5f, .5f - theta * M_1_PI) + Vec2(_Settings._SkyBoxRotation / 360.f, 0.0f);

    if (_Settings._Sampling >= SamplingMode::Bilinear)
      return _Scene.GetEnvMap().BiLinearSample(uv);
    else
      return _Scene.GetEnvMap().Sample(uv);
  }

  return Vec4(0.f);
}

// ----------------------------------------------------------------------------
// RenderBackground
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RenderBackground(float iTop, float iRight)
{
  int width = _Settings._RenderResolution.x;
  int height = _Settings._RenderResolution.y;

  float zNear, zFar;
  _Scene.GetCamera().GetZNearFar(zNear, zFar);

  if (_Settings._EnableBackGround)
  {
    Vec3 bottomLeft = _Scene.GetCamera().GetForward() * zNear - iRight * _Scene.GetCamera().GetRight() - iTop * _Scene.GetCamera().GetUp();
    Vec3 dX = _Scene.GetCamera().GetRight() * (2 * iRight / width);
    Vec3 dY = _Scene.GetCamera().GetUp() * (2 * iTop / height);

    if (TiledRendering())
    {
      for ( auto & tile : _Tiles )
        JobSystem::Get().Execute([this, bottomLeft, dX, dY, &tile]() { this->RenderBackground(bottomLeft, dX, dY, tile); });
      JobSystem::Get().Wait();
      _Stats._TileJobs += _Tiles.size();
    }
    else
    {
      for ( int y = 0; y < height; ++y )
        JobSystem::Get().Execute([this, y, bottomLeft, dX, dY]() { this->RenderBackgroundRows(y, y + 1, bottomLeft, dX, dY); });
      JobSystem::Get().Wait();
    }
  }
  else
  {
    const Vec4 backgroundColor(_Settings._BackgroundColor.x, _Settings._BackgroundColor.y, _Settings._BackgroundColor.z, 1.f);
    std::fill(policy, _ImageBuffer._ColorBuffer.begin(), _ImageBuffer._ColorBuffer.end(), backgroundColor);
  }

  return 0;
}

// ----------------------------------------------------------------------------
// RenderUncoveredBackground
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RenderUncoveredBackground(float iTop, float iRight)
{
  const int width = _Settings._RenderResolution.x;
  const int height = _Settings._RenderResolution.y;
  float zNear, zFar;
  _Scene.GetCamera().GetZNearFar(zNear, zFar);
  const Vec4 backgroundColor(_Settings._BackgroundColor.x, _Settings._BackgroundColor.y, _Settings._BackgroundColor.z, 1.f);
  const Vec3 bottomLeft = _Scene.GetCamera().GetForward() * zNear - iRight * _Scene.GetCamera().GetRight() - iTop * _Scene.GetCamera().GetUp();
  const Vec3 dX = _Scene.GetCamera().GetRight() * (2 * iRight / width);
  const Vec3 dY = _Scene.GetCamera().GetUp() * (2 * iTop / height);

  const auto renderTiles = [this, bottomLeft, dX, dY, backgroundColor](unsigned int iBegin, unsigned int iEnd) {
    for ( unsigned int tileIndex = iBegin; tileIndex < iEnd; ++tileIndex )
    {
      const rd::Tile & tile = _Tiles[tileIndex];
      for ( int y = 0; y < tile._Height; ++y )
      {
        const int globalY = tile._Y + y;
        for ( int x = 0; x < tile._Width; ++x )
        {
          const unsigned int localPixelIndex = y * tile._Width + x;
          if ( tile._CompactHitGenerations[localPixelIndex] == tile._CompactGeneration )
            continue;
          const int globalX = tile._X + x;
          if ( _Settings._EnableBackGround )
          {
            const Vec3 worldP = glm::normalize(bottomLeft + dX * static_cast<float>(globalX) + dY * static_cast<float>(globalY));
            _ImageBuffer._ColorBuffer[globalX + RenderWidth() * globalY] = SampleEnvMap(worldP);
          }
          else
            _ImageBuffer._ColorBuffer[globalX + RenderWidth() * globalY] = backgroundColor;
        }
      }
    }
  };
  for ( unsigned int i = 0; i < _Tiles.size(); ++i )
    JobSystem::Get().Execute([&renderTiles, i]() { renderTiles(i, i + 1); });
  JobSystem::Get().Wait();
  _Stats._TileJobs += _Tiles.size();
  return 0;
}

// ----------------------------------------------------------------------------
// RenderVisibleLights
// ----------------------------------------------------------------------------
void SoftwareRasterizer::RenderVisibleLights()
{
  const int width  = RenderWidth();
  const int height = RenderHeight();
  if ( ( width <= 0 ) || ( height <= 0 ) || _ImageBuffer._ColorBuffer.empty() )
    return;

  Camera & cam = _Scene.GetCamera();
  const float aspect = static_cast<float>(width) / static_cast<float>(height);

  Mat4x4 view(1.0f);
  Mat4x4 proj(1.0f);
  cam.ComputeLookAtMatrix(view);
  cam.ComputeProjMatrix(aspect, proj);

  const Mat4x4 viewProj    = proj * view;
  const Mat4x4 invViewProj = glm::inverse(viewProj);
  const Vec3   camPos      = cam.GetPos();
  const Vec3   camForward  = glm::normalize(cam.GetForward());
  const bool   ortho       = cam.IsOrthographic();
  const bool   tiled       = TiledRendering();
  const bool   useWBuffer  = _Settings._WBuffer;

  float zNear = 0.0f;
  float zFar  = 1.0f;
  cam.GetZNearFar(zNear, zFar);

  auto intersectSphere = []( const Vec3 & iCenter, float iRadius, const Vec3 & iOrig, const Vec3 & iDir, float & oHitT ) -> bool {
    const Vec3 oc = iOrig - iCenter;
    const float halfB = glm::dot(oc, iDir);
    const float c = glm::dot(oc, oc) - iRadius * iRadius;
    const float disc = halfB * halfB - c;
    if ( disc < 0.0f )
      return false;

    const float sqrtDisc = std::sqrt(disc);
    float t = -halfB - sqrtDisc;
    if ( t <= 1e-4f )
      t = -halfB + sqrtDisc;
    if ( t <= 1e-4f )
      return false;

    oHitT = t;
    return true;
  };

  auto intersectQuad = []( const Vec3 & iOrig, const Vec3 & iDirU, const Vec3 & iDirV, const Vec3 & iRayOrig, const Vec3 & iRayDir, float & oHitT ) -> bool {
    const Vec3 cr = glm::cross(iDirU, iDirV);
    const float crLen = glm::length(cr);
    if ( crLen <= 1e-6f )
      return false;

    const Vec3 n = cr / crLen;
    const float denom = glm::dot(n, iRayDir);
    if ( std::abs(denom) <= 1e-6f )
      return false;

    const float t = glm::dot(iOrig - iRayOrig, n) / denom;
    if ( t <= 1e-4f )
      return false;

    const Vec3 p = ( iRayOrig + t * iRayDir ) - iOrig;
    const float u = glm::dot(p, iDirU);
    const float uLenSq = glm::dot(iDirU, iDirU);
    if ( ( u >= 0.0f ) && ( u <= uLenSq ) )
    {
      const float v = glm::dot(p, iDirV);
      const float vLenSq = glm::dot(iDirV, iDirV);
      if ( ( v >= 0.0f ) && ( v <= vLenSq ) )
      {
        oHitT = t;
        return true;
      }
    }

    return false;
  };

  const int nbLights = _Scene.GetNbLights();
  for ( int i = 0; i < nbLights; ++i )
  {
    const Light * light = _Scene.GetLight(i);
    if ( !light )
      continue;

    const int typeInt = static_cast<int>(light->_Type + 0.5f);
    if ( typeInt == static_cast<int>(LightType::DistantLight) )
      continue;

    const bool isSphere = ( typeInt == static_cast<int>(LightType::SphereLight) );
    const bool isRect   = ( typeInt == static_cast<int>(LightType::RectLight) );
    if ( !isSphere && !isRect )
      continue;

    const float radius = std::max(light->_Radius, 0.02f);

    Vec3 corners[8];
    int cornerCount = 0;
    if ( isSphere )
    {
      if ( glm::dot(light->_Pos - camPos, camForward) + radius <= zNear )
        continue;

      for ( int c = 0; c < 8; ++c )
      {
        corners[c] = light->_Pos + Vec3(
          ( c & 1 ) ? radius : -radius,
          ( c & 2 ) ? radius : -radius,
          ( c & 4 ) ? radius : -radius);
      }
      cornerCount = 8;
    }
    else
    {
      corners[0] = light->_Pos;
      corners[1] = light->_Pos + light->_DirU;
      corners[2] = light->_Pos + light->_DirV;
      corners[3] = light->_Pos + light->_DirU + light->_DirV;
      cornerCount = 4;
    }

    float fMinX = static_cast<float>(width);
    float fMinY = static_cast<float>(height);
    float fMaxX = -1.0f;
    float fMaxY = -1.0f;
    bool anyBehind = false;
    bool allBehind = true;

    for ( int c = 0; c < cornerCount; ++c )
    {
      const Vec4 clip = viewProj * Vec4(corners[c], 1.0f);
      if ( clip.w <= 1e-4f )
      {
        anyBehind = true;
        continue;
      }
      allBehind = false;
      const float ndcX = clip.x / clip.w;
      const float ndcY = clip.y / clip.w;
      const float sx = ( ndcX * 0.5f + 0.5f ) * static_cast<float>(width);
      const float sy = ( ndcY * 0.5f + 0.5f ) * static_cast<float>(height);
      fMinX = std::min(fMinX, sx);
      fMinY = std::min(fMinY, sy);
      fMaxX = std::max(fMaxX, sx);
      fMaxY = std::max(fMaxY, sy);
    }

    if ( allBehind )
      continue;

    int minX = 0;
    int minY = 0;
    int maxX = width - 1;
    int maxY = height - 1;
    if ( !anyBehind )
    {
      minX = std::max(0, static_cast<int>(std::floor(fMinX)) - 1);
      minY = std::max(0, static_cast<int>(std::floor(fMinY)) - 1);
      maxX = std::min(width - 1, static_cast<int>(std::ceil(fMaxX)) + 1);
      maxY = std::min(height - 1, static_cast<int>(std::ceil(fMaxY)) + 1);
      if ( ( minX > maxX ) || ( minY > maxY ) )
        continue;
    }

    const Vec3 emitColor = glm::clamp(light->_Emission * std::max(light->_Intensity, 0.01f), Vec3(0.0f), Vec3(1.0f));
    const RGBA8 lightRgba(emitColor, 1.0f);

    for ( int y = minY; y <= maxY; ++y )
    {
      const float ndcY = 2.0f * ( static_cast<float>(y) + 0.5f ) / static_cast<float>(height) - 1.0f;
      for ( int x = minX; x <= maxX; ++x )
      {
        const float ndcX = 2.0f * ( static_cast<float>(x) + 0.5f ) / static_cast<float>(width) - 1.0f;

        Vec4 nearPt = invViewProj * Vec4(ndcX, ndcY, -1.0f, 1.0f);
        Vec4 farPt  = invViewProj * Vec4(ndcX, ndcY,  1.0f, 1.0f);
        if ( std::abs(nearPt.w) > 1e-8f )
          nearPt /= nearPt.w;
        if ( std::abs(farPt.w) > 1e-8f )
          farPt /= farPt.w;

        const Vec3 rayOrig = ortho ? Vec3(nearPt) : camPos;
        const Vec3 dirRaw  = ortho ? camForward : ( Vec3(farPt) - rayOrig );
        const float dirLen = glm::length(dirRaw);
        if ( dirLen <= 1e-8f )
          continue;
        const Vec3 rayDir = dirRaw / dirLen;

        float hitT = 0.0f;
        const bool hit = isSphere
          ? intersectSphere(light->_Pos, radius, rayOrig, rayDir, hitT)
          : intersectQuad(light->_Pos, light->_DirU, light->_DirV, rayOrig, rayDir, hitT);
        if ( !hit )
          continue;

        const Vec3 worldHit = rayOrig + rayDir * hitT;
        float hitDepth = 0.0f;
        if ( useWBuffer )
        {
          hitDepth = glm::dot(worldHit - camPos, camForward);
          if ( ( hitDepth < zNear ) || ( hitDepth > zFar ) )
            continue;
        }
        else
        {
          const Vec4 clipHit = viewProj * Vec4(worldHit, 1.0f);
          if ( std::abs(clipHit.w) <= 1e-6f )
            continue;
          hitDepth = clipHit.z / clipHit.w;
          if ( ( hitDepth < -1.0f ) || ( hitDepth > 1.0f ) )
            continue;
        }

        if ( tiled )
        {
          const int tx = x / static_cast<int>(_TileSize);
          const int ty = y / static_cast<int>(_TileSize);
          if ( ( tx < 0 ) || ( tx >= _TileCountX ) || ( ty < 0 ) || ( ty >= _TileCountY ) )
            continue;
          rd::Tile & tile = _Tiles[static_cast<size_t>(ty) * static_cast<size_t>(_TileCountX) + static_cast<size_t>(tx)];
          const int localIdx = ( y - tile._Y ) * tile._Width + ( x - tile._X );
          if ( ( localIdx < 0 ) || ( static_cast<size_t>(localIdx) >= tile._LocalFB._DepthBuffer.size() ) )
            continue;
          if ( hitDepth < tile._LocalFB._DepthBuffer[static_cast<size_t>(localIdx)] )
          {
            tile._LocalFB._DepthBuffer[static_cast<size_t>(localIdx)] = hitDepth;
            _ImageBuffer._ColorBuffer[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] = lightRgba;
          }
        }
        else
        {
          const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x);
          if ( hitDepth < _ImageBuffer._DepthBuffer[idx] )
          {
            _ImageBuffer._DepthBuffer[idx] = hitDepth;
            _ImageBuffer._ColorBuffer[idx] = lightRgba;
          }
        }
      }
    }
  }
}

// ----------------------------------------------------------------------------
// RenderBackgroundRows
// ----------------------------------------------------------------------------
void SoftwareRasterizer::RenderBackgroundRows(int iStartY, int iEndY, Vec3 iBottomLeft, Vec3 iDX, Vec3 iDY)
{
  int width = _Settings._RenderResolution.x;

  for (int y = iStartY; y < iEndY; ++y)
  {
    for (int x = 0; x < width; ++x)
    {
      Vec3 worldP = glm::normalize(iBottomLeft + iDX * (float)x + iDY * (float)y);
      _ImageBuffer._ColorBuffer[x + width * y] = this->SampleEnvMap(worldP);
    }
  }
}

// ----------------------------------------------------------------------------
// RenderBackground
// ----------------------------------------------------------------------------
void SoftwareRasterizer::RenderBackground(Vec3 iBottomLeft, Vec3 iDX, Vec3 iDY, RasterData::Tile& ioTile)
{
  // Precompute offsets to avoid repeated calculation
  const int tileX = ioTile._X;
  const int tileY = ioTile._Y;
  const int width = ioTile._Width;
  const int height = ioTile._Height;
  Vec3 base = iBottomLeft + iDX * (float)tileX + iDY * (float)tileY;

  for (int y = 0; y < height; ++y)
  {
    Vec3 rowStart = base + iDY * (float)y;
    for (int x = 0; x < width; ++x)
    {
      Vec3 worldP = glm::normalize(rowStart + iDX * (float)x);
      ioTile._LocalFB._ColorBuffer[x + width * y] = SampleEnvMap(worldP);
    }
  }
}

// ----------------------------------------------------------------------------
// RenderScene
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RenderScene()
{
  const double sceneStartTime = SoftwareNowSeconds();
  _PassEnabled[TimingRenderScene] = true;
  _PassEnabled[TimingProcessVertices] = true;
  _PassEnabled[TimingClipTriangles] = false;
  _PassEnabled[TimingRasterize] = false;
  _PassEnabled[TimingProcessFragments] = false;
  _PassTimes[TimingClipTriangles] = 0.;
  _PassTimes[TimingRasterize] = 0.;
  _PassTimes[TimingProcessFragments] = 0.;

  const double verticesStartTime = SoftwareNowSeconds();
  int ko = ProcessVertices();
  _PassTimes[TimingProcessVertices] = SoftwareNowSeconds() - verticesStartTime;

  if (!ko)
  {
    Mat4x4 RasterM;
    _Scene.GetCamera().ComputeRasterMatrix(RenderWidth(), RenderHeight(), RasterM);

    _PassEnabled[TimingClipTriangles] = true;
    const double clipStartTime = SoftwareNowSeconds();
    ko = ClipTriangles(RasterM);
    _PassTimes[TimingClipTriangles] = SoftwareNowSeconds() - clipStartTime;
  }

  if (!ko)
  {
    _PassEnabled[TimingRasterize] = true;
    const double rasterStartTime = SoftwareNowSeconds();
    ko = Rasterize();
    _PassTimes[TimingRasterize] = SoftwareNowSeconds() - rasterStartTime;
  }

  if (!ko)
  {
    _PassEnabled[TimingProcessFragments] = true;
    const double fragmentsStartTime = SoftwareNowSeconds();
    ko = ProcessFragments();
    _PassTimes[TimingProcessFragments] = SoftwareNowSeconds() - fragmentsStartTime;
  }

  _PassTimes[TimingRenderScene] = SoftwareNowSeconds() - sceneStartTime;

  return ko;
}

// ----------------------------------------------------------------------------
// ProcessVertices
// ----------------------------------------------------------------------------
int SoftwareRasterizer::ProcessVertices()
{
  Mat4x4 M(1.f);

  Mat4x4 V;
  _Scene.GetCamera().ComputeLookAtMatrix(V);

  float ratio = RenderWidth() / float(RenderHeight());
  float top, right;
  Mat4x4 P;
  _Scene.GetCamera().ComputeProjMatrix(ratio, P, &top, &right);

  int nbVertices = static_cast<int>(_VertexBuffer.size());
  _ProjVerticesBuf.resize(nbVertices);
  _ProjVerticesBuf.reserve(nbVertices * 2);
  _VisibleInstanceRanges.clear();
  _TriangleVisible.assign(_Triangles.size(), 0);
  _Stats._VisibleInstances = 0;
  _Stats._RejectedInstances = 0;
  _Stats._AvoidedVertices = 0;
  _Stats._AvoidedTriangles = 0;
  _Stats._TransformedVertices = 0;
  const Mat4x4 viewProjection = P * V;
  for ( int instanceID = 0; instanceID < static_cast<int>(_InstanceRanges.size()); ++instanceID )
  {
    const CompiledInstanceRange & range = _InstanceRanges[instanceID];
    if ( !range._Visible )
      continue;
    if ( IsInstanceVisible(range, viewProjection) )
    {
      _VisibleInstanceRanges.push_back(instanceID);
      _Stats._VisibleInstances++;
      _Stats._TransformedVertices += range._VertexCount;
      for ( int triangle = range._TriangleStart; triangle < range._TriangleStart + range._TriangleCount; ++triangle )
        _TriangleVisible[triangle] = 1;
    }
    else
    {
      _Stats._RejectedInstances++;
      _Stats._AvoidedVertices += range._VertexCount;
      _Stats._AvoidedTriangles += range._TriangleCount;
    }
  }

  const auto processRanges = [this, M, V, P](unsigned int iBegin, unsigned int iEnd) {
    for ( unsigned int rangeIndex = iBegin; rangeIndex < iEnd; ++rangeIndex )
    {
      const CompiledInstanceRange & range = _InstanceRanges[_VisibleInstanceRanges[rangeIndex]];
      const int vertexBegin = range._VertexStart;
      const int vertexEnd = range._VertexStart + range._VertexCount;
      if (_EnableSIMD)
      {
#if defined(SIMD_AVX2)
        this->ProcessVerticesAVX2(M, V, P, vertexBegin, vertexEnd);
#elif defined(SIMD_ARM_NEON)
        this->ProcessVerticesARM(M, V, P, vertexBegin, vertexEnd);
#else
        this->ProcessVertices(M, V, P, vertexBegin, vertexEnd);
#endif
      }
      else
        this->ProcessVertices(M, V, P, vertexBegin, vertexEnd);
    }
  };

  if ( _EnableFrustumCulling )
  {
    const unsigned int rangeCount = static_cast<unsigned int>(_VisibleInstanceRanges.size());
    const unsigned int workerCount = std::max(1u, std::min(JobSystem::Get().GetThreadCount(), rangeCount));
    const unsigned int verticesPerJob = std::max(1u,
      static_cast<unsigned int>((_Stats._TransformedVertices + workerCount - 1) / workerCount));
    unsigned int rangeBegin = 0;
    unsigned int verticesInJob = 0;
    unsigned int jobsRemaining = workerCount;
    for ( unsigned int rangeIndex = 0; rangeIndex < rangeCount; ++rangeIndex )
    {
      verticesInJob += _InstanceRanges[_VisibleInstanceRanges[rangeIndex]]._VertexCount;
      if ( jobsRemaining > 1 && verticesInJob >= verticesPerJob )
      {
        const unsigned int rangeEnd = rangeIndex + 1;
        JobSystem::Get().Execute([&processRanges, rangeBegin, rangeEnd]() {
          processRanges(rangeBegin, rangeEnd);
        });
        rangeBegin = rangeEnd;
        verticesInJob = 0;
        jobsRemaining--;
      }
    }
    if ( rangeBegin < rangeCount )
      JobSystem::Get().Execute([&processRanges, rangeBegin, rangeCount]() {
        processRanges(rangeBegin, rangeCount);
      });
    JobSystem::Get().Wait();
  }
  else
  {
    for ( int vertexBegin = 0; vertexBegin < nbVertices; vertexBegin += 512 )
    {
      const int vertexEnd = std::min(nbVertices, vertexBegin + 512);
      JobSystem::Get().Execute([this, M, V, P, vertexBegin, vertexEnd]() {
        if ( _EnableSIMD )
        {
#if defined(SIMD_AVX2)
          this->ProcessVerticesAVX2(M, V, P, vertexBegin, vertexEnd);
#elif defined(SIMD_ARM_NEON)
          this->ProcessVerticesARM(M, V, P, vertexBegin, vertexEnd);
#else
          this->ProcessVertices(M, V, P, vertexBegin, vertexEnd);
#endif
        }
        else
          this->ProcessVertices(M, V, P, vertexBegin, vertexEnd);
      });
    }
    JobSystem::Get().Wait();
  }

  return 0;
}

// ----------------------------------------------------------------------------
// ProcessVertices
// ----------------------------------------------------------------------------
void SoftwareRasterizer::ProcessVertices(const Mat4x4& iM, const Mat4x4& iV, const Mat4x4& iP, int iStartInd, int iEndInd)
{
  DefaultVertexShader vertexShader(iM, iV, iP);

  for (int i = iStartInd; i < iEndInd; ++i)
  {
    vertexShader.Process(_VertexBuffer[i], _ProjVerticesBuf[i]);
  }
}

#ifdef SIMD_AVX2
// ----------------------------------------------------------------------------
// ProcessVertices
// ----------------------------------------------------------------------------
void SoftwareRasterizer::ProcessVerticesAVX2(const Mat4x4& iM, const Mat4x4& iV, const Mat4x4& iP, int iStartInd, int iEndInd)
{
  DefaultVertexShaderAVX2 vertexShader(iM, iV, iP);

  for (int i = iStartInd; i < iEndInd; ++i)
  {
    vertexShader.Process(_VertexBuffer[i], _ProjVerticesBuf[i]);
  }
}
#endif

#ifdef SIMD_ARM_NEON
// ----------------------------------------------------------------------------
// ProcessVerticesARM
// ----------------------------------------------------------------------------
void SoftwareRasterizer::ProcessVerticesARM(const Mat4x4& iM, const Mat4x4& iV, const Mat4x4& iP, int iStartInd, int iEndInd)
{
  DefaultVertexShaderARM vertexShader(iM, iV, iP);

  for (int i = iStartInd; i < iEndInd; ++i)
  {
    vertexShader.Process(_VertexBuffer[i], _ProjVerticesBuf[i]);
  }
}
#endif

// ----------------------------------------------------------------------------
// ClipTriangles
// ----------------------------------------------------------------------------
int SoftwareRasterizer::ClipTriangles(const Mat4x4& iRasterM)
{
  int nbTriangles = static_cast<int>(_Triangles.size());

  for ( unsigned int i = 0; i < _NbJobs; ++i )
  {
    _RasterTrianglesBuf[i].clear();
    _ClippedVerticesBuf[i].clear();
  }

  for (unsigned int i = 0; i < _NbJobs; ++i)
  {
    int startInd = (nbTriangles / _NbJobs) * i;
    int endInd = (i == _NbJobs - 1) ? (nbTriangles) : (startInd + (nbTriangles / _NbJobs));
    if (startInd >= endInd)
      continue;

    JobSystem::Get().Execute([this, iRasterM, i, startInd, endInd]() { this->ClipTriangles(iRasterM, i, startInd, endInd); });
  }

  JobSystem::Get().Wait();

  size_t generatedVertexCount = 0;
  for ( const auto & clippedVertices : _ClippedVerticesBuf )
    generatedVertexCount += clippedVertices.size();
  _ProjVerticesBuf.reserve(_ProjVerticesBuf.size() + generatedVertexCount);

  for ( unsigned int i = 0; i < _NbJobs; ++i )
  {
    const int vertexOffset = static_cast<int>(_ProjVerticesBuf.size());
    _ProjVerticesBuf.insert(_ProjVerticesBuf.end(), _ClippedVerticesBuf[i].begin(), _ClippedVerticesBuf[i].end());
    for ( rd::RasterTriangle & rasterTri : _RasterTrianglesBuf[i] )
    {
      for ( int vertex = 0; vertex < 3; ++vertex )
      {
        if ( rasterTri._Indices[vertex] < 0 )
          rasterTri._Indices[vertex] = vertexOffset - rasterTri._Indices[vertex] - 1;
      }
    }
  }

  _Stats._ClippedTriangles = 0;
  for ( const auto & rasterTriangles : _RasterTrianglesBuf )
    _Stats._ClippedTriangles += rasterTriangles.size();

  return 0;
}

// ----------------------------------------------------------------------------
// ClipTriangles
// SutherlandHodgman algorithm
// ----------------------------------------------------------------------------
void SoftwareRasterizer::ClipTriangles(const Mat4x4& iRasterM, int iThreadBin, int iStartInd, int iEndInd)
{
  if ( _RasterTrianglesBuf[iThreadBin].capacity() < static_cast<size_t>(iEndInd - iStartInd) )
    _RasterTrianglesBuf[iThreadBin].reserve(iEndInd - iStartInd);
  std::vector<rd::ProjectedVertex> & clippedVertices = _ClippedVerticesBuf[iThreadBin];

  for (int i = iStartInd; i < iEndInd; ++i)
  {
    if ( i < static_cast<int>(_TriangleVisible.size()) && !_TriangleVisible[i] )
      continue;
    rd::Triangle& tri = _Triangles[i];
    const rd::ProjectedVertex sourceVertices[3] = {
      _ProjVerticesBuf[tri._Indices[0]],
      _ProjVerticesBuf[tri._Indices[1]],
      _ProjVerticesBuf[tri._Indices[2]] };

    uint32_t clipCode0 = SutherlandHodgman::ComputeClipCode(sourceVertices[0]._ProjPos);
    uint32_t clipCode1 = SutherlandHodgman::ComputeClipCode(sourceVertices[1]._ProjPos);
    uint32_t clipCode2 = SutherlandHodgman::ComputeClipCode(sourceVertices[2]._ProjPos);

    if (clipCode0 | clipCode1 | clipCode2)
    {
      // Check the clipping codes correctness
      if (!(clipCode0 & clipCode1 & clipCode2))
      {
        Polygon poly = SutherlandHodgman::ClipTriangle(
          sourceVertices[0]._ProjPos,
          sourceVertices[1]._ProjPos,
          sourceVertices[2]._ProjPos,
          (clipCode0 ^ clipCode1) | (clipCode1 ^ clipCode2) | (clipCode2 ^ clipCode0));

        for (int j = 2; j < poly.Size(); ++j)
        {
          // Preserve winding
          Polygon::Point Points[3] = { poly[0], poly[j - 1], poly[j] };

          rd::RasterTriangle rasterTri;
          rd::Varying clippedVaryings[3];
          for (int k = 0; k < 3; ++k)
          {
            if (Points[k]._Distances.x == 1.f)
            {
              rasterTri._Indices[k] = tri._Indices[0]; // == V0
              clippedVaryings[k] = sourceVertices[0]._Attrib;
            }
            else if (Points[k]._Distances.y == 1.f)
            {
              rasterTri._Indices[k] = tri._Indices[1]; // == V1
              clippedVaryings[k] = sourceVertices[1]._Attrib;
            }
            else if (Points[k]._Distances.z == 1.f)
            {
              rasterTri._Indices[k] = tri._Indices[2]; // == V2
              clippedVaryings[k] = sourceVertices[2]._Attrib;
            }
            else
            {
              rd::ProjectedVertex newProjVert;
              newProjVert._ProjPos = Points[k]._Pos;
              newProjVert._Attrib = sourceVertices[0]._Attrib * Points[k]._Distances.x +
                sourceVertices[1]._Attrib * Points[k]._Distances.y +
                sourceVertices[2]._Attrib * Points[k]._Distances.z;
              clippedVaryings[k] = newProjVert._Attrib;
              rasterTri._Indices[k] = -static_cast<int>(clippedVertices.size()) - 1;
              clippedVertices.emplace_back(newProjVert);
            }

            Vec3 homogeneousProjPos; // NDC space
            rasterTri._InvW[k] = 1.f / Points[k]._Pos.w;
            homogeneousProjPos.x = Points[k]._Pos.x * rasterTri._InvW[k];
            homogeneousProjPos.y = Points[k]._Pos.y * rasterTri._InvW[k];
            homogeneousProjPos.z = Points[k]._Pos.z * rasterTri._InvW[k];

            rasterTri._V[k] = MathUtil::TransformPoint(homogeneousProjPos, iRasterM); // to screen space

            rasterTri._BBox.Insert(rasterTri._V[k]);
          }

          if (!MathUtil::EdgeFunctionCoefficients(rasterTri._V[0], rasterTri._V[1], rasterTri._V[2], rasterTri._EdgeA, rasterTri._EdgeB, rasterTri._EdgeC, rasterTri._InvArea))
            continue;

          if (rasterTri._InvArea < 0.f)
            continue;

          rasterTri._MatID = tri._MatID;
          rasterTri._Normal = tri._Normal;

          const Vec3 dp1 = clippedVaryings[1]._WorldPos - clippedVaryings[0]._WorldPos;
          const Vec3 dp2 = clippedVaryings[2]._WorldPos - clippedVaryings[0]._WorldPos;
          const Vec2 duv1 = clippedVaryings[1]._UV - clippedVaryings[0]._UV;
          const Vec2 duv2 = clippedVaryings[2]._UV - clippedVaryings[0]._UV;
          const float determinant = duv1.x * duv2.y - duv1.y * duv2.x;
          if ( abs(determinant) > EPSILON )
          {
            rasterTri._Tangent = glm::normalize(( dp1 * duv2.y - dp2 * duv1.y ) / determinant);
            rasterTri._Bitangent = glm::normalize(glm::cross(rasterTri._Normal, rasterTri._Tangent)) * glm::sign(determinant);
          }
          else
          {
            const Vec3 up = ( abs(rasterTri._Normal.z) < .999f ) ? Vec3(0.f, 0.f, 1.f) : Vec3(1.f, 0.f, 0.f);
            rasterTri._Tangent = glm::normalize(glm::cross(up, rasterTri._Normal));
            rasterTri._Bitangent = glm::cross(rasterTri._Normal, rasterTri._Tangent);
          }

          this -> ComputeLOD(rasterTri, clippedVaryings);

          _RasterTrianglesBuf[iThreadBin].emplace_back(std::move(rasterTri));
        }
      }
    }
    else
    {
      // No clipping needed
      rd::RasterTriangle rasterTri;
      for (int j = 0; j < 3; ++j)
      {
        rasterTri._Indices[j] = tri._Indices[j];

        const rd::ProjectedVertex& projVert = sourceVertices[j];

        Vec3 homogeneousProjPos; // NDC space
        rasterTri._InvW[j] = 1.f / projVert._ProjPos.w;
        homogeneousProjPos.x = projVert._ProjPos.x * rasterTri._InvW[j];
        homogeneousProjPos.y = projVert._ProjPos.y * rasterTri._InvW[j];
        homogeneousProjPos.z = projVert._ProjPos.z * rasterTri._InvW[j];

        rasterTri._V[j] = MathUtil::TransformPoint(homogeneousProjPos, iRasterM); // to screen space

        rasterTri._BBox.Insert(rasterTri._V[j]);
      }

      if (!MathUtil::EdgeFunctionCoefficients(rasterTri._V[0], rasterTri._V[1], rasterTri._V[2], rasterTri._EdgeA, rasterTri._EdgeB, rasterTri._EdgeC, rasterTri._InvArea))
        continue;

      if (rasterTri._InvArea < 0.f)
        continue;

      rasterTri._MatID = tri._MatID;
      rasterTri._Normal = tri._Normal;

      const rd::Varying sourceVaryings[3] = {
        sourceVertices[0]._Attrib,
        sourceVertices[1]._Attrib,
        sourceVertices[2]._Attrib };
      const rd::Varying & v0 = sourceVaryings[0];
      const rd::Varying & v1 = sourceVaryings[1];
      const rd::Varying & v2 = sourceVaryings[2];
      Vec3 dp1 = v1._WorldPos - v0._WorldPos;
      Vec3 dp2 = v2._WorldPos - v0._WorldPos;
      Vec2 duv1 = v1._UV - v0._UV;
      Vec2 duv2 = v2._UV - v0._UV;
      float determinant = duv1.x * duv2.y - duv1.y * duv2.x;
      if ( abs(determinant) > EPSILON )
      {
        rasterTri._Tangent = glm::normalize((dp1 * duv2.y - dp2 * duv1.y) / determinant);
        rasterTri._Bitangent = glm::normalize(glm::cross(rasterTri._Normal, rasterTri._Tangent)) * glm::sign(determinant);
      }
      else
      {
        Vec3 up = ( abs(rasterTri._Normal.z) < 0.999f ) ? Vec3(0.f, 0.f, 1.f) : Vec3(1.f, 0.f, 0.f);
        rasterTri._Tangent = glm::normalize(glm::cross(up, rasterTri._Normal));
        rasterTri._Bitangent = glm::cross(rasterTri._Normal, rasterTri._Tangent);
      }

      this -> ComputeLOD(rasterTri, sourceVaryings);

      _RasterTrianglesBuf[iThreadBin].emplace_back(std::move(rasterTri));
    }
  }
}

// ----------------------------------------------------------------------------
// ComputeLOD
// ----------------------------------------------------------------------------
void SoftwareRasterizer::ComputeLOD( RasterData::RasterTriangle & ioRasterTri, const RasterData::Varying iVaryings[3] )
{
  ioRasterTri._LOD = 0.f;

  if ( ( ioRasterTri._MatID >= 0 ) && ( ioRasterTri._MatID < (int)_Scene.GetMaterials().size() ) )
  {
    const auto & mat = _Scene.GetMaterials()[ioRasterTri._MatID];
    if ( mat._BaseColorTexId >= 0 )
    {
      const Texture * tex = _Scene.GetTextures()[(unsigned int)mat._BaseColorTexId];
      if ( tex )
      {
        const Vec2 uv0 = iVaryings[0]._UV;
        const Vec2 uv1 = iVaryings[1]._UV;
        const Vec2 uv2 = iVaryings[2]._UV;

        // screen-space positions
        Vec2 p0 = Vec2(ioRasterTri._V[0].x, ioRasterTri._V[0].y);
        Vec2 p1 = Vec2(ioRasterTri._V[1].x, ioRasterTri._V[1].y);
        Vec2 p2 = Vec2(ioRasterTri._V[2].x, ioRasterTri._V[2].y);

        float dUdx = 0.f, dUdy = 0.f, dVdx = 0.f, dVdy = 0.f;
        if ( !ComputeTriangleUVPartials(p0, p1, p2, uv0, uv1, uv2, dUdx, dUdy, dVdx, dVdy) )
        {
          float rhoX = sqrtf(dUdx * dUdx + dVdx * dVdx);
          float rhoY = sqrtf(dUdy * dUdy + dVdy * dVdy);
          float rho  = std::max(rhoX, rhoY);

          float maxDim = static_cast<float>(std::max(tex -> GetWidth(), tex -> GetHeight()));
          float lambda = rho * maxDim;
          if ( lambda > EPSILON )
            ioRasterTri._LOD = std::max(0.f, log2f(lambda));
        }
      }
    }
  }
}

// ----------------------------------------------------------------------------
// Rasterize
// ----------------------------------------------------------------------------
int SoftwareRasterizer::Rasterize()
{
  if (TiledRendering())
  {
    const auto binRanges = [this](unsigned int iBegin, unsigned int iEnd) {
      for ( unsigned int i = iBegin; i < iEnd; ++i )
        this->BinTrianglesToTiles(i);
    };
    for ( unsigned int i = 0; i < _NbJobs; ++i )
      JobSystem::Get().Execute([&binRanges, i]() { binRanges(i, i + 1); });
    JobSystem::Get().Wait();

    for ( const auto & tile : _Tiles )
    {
      for ( const auto & bin : tile._RasterTrisBins )
        _Stats._BinnedTriangles += bin.size();
    }

    const auto rasterizeTiles = [this](unsigned int iBegin, unsigned int iEnd) {
      for ( unsigned int tileIndex = iBegin; tileIndex < iEnd; ++tileIndex )
      {
        rd::Tile & tile = _Tiles[tileIndex];
        unsigned int totalTris = 0;
        for ( const auto & bin : tile._RasterTrisBins )
          totalTris += static_cast<unsigned int>(bin.size());
        if ( !totalTris )
          continue;
        if (_EnableSIMD)
        {
#if defined(SIMD_AVX2)
          this->RasterizeAVX2(tile);
#elif defined (SIMD_ARM_NEON)
          this->RasterizeARM(tile);
#else
          this->Rasterize(tile);
#endif
        }
        else
          this->Rasterize(tile);
      }
    };
    for ( unsigned int i = 0; i < _Tiles.size(); ++i )
      JobSystem::Get().Execute([&rasterizeTiles, i]() { rasterizeTiles(i, i + 1); });
    JobSystem::Get().Wait();
    _Stats._TileJobs += _Tiles.size();
    for ( const auto & tile : _Tiles )
    {
      _Stats._DepthWinningPixels += tile._DepthWins;
      _Stats._CoveredPixels += tile._CoveredCount;
      _Stats._MaskedFragmentsTested += tile._MaskedTested;
      _Stats._MaskedFragmentsRejected += tile._MaskedRejected;
    }
  }
  else
  {
    for (unsigned int i = 0; i < _NbJobs; ++i)
      _Fragments[i].clear();

    int height = _Settings._RenderResolution.y;

    for (unsigned int i = 0; i < _NbJobs; ++i)
    {
      int startY = (height / _NbJobs) * i;
      int endY = (i == _NbJobs - 1) ? (height) : (startY + (height / _NbJobs));

      JobSystem::Get().Execute([this, i, startY, endY]() { this->Rasterize(i, startY, endY); });
    }
    JobSystem::Get().Wait();
    for ( unsigned int i = 0; i < _NbJobs; ++i )
    {
      _Stats._MaskedFragmentsTested += _MaskedTestedBuf[i];
      _Stats._MaskedFragmentsRejected += _MaskedRejectedBuf[i];
      _MaskedTestedBuf[i] = 0;
      _MaskedRejectedBuf[i] = 0;
    }
  }

  return 0;
}

// ----------------------------------------------------------------------------
// Rasterize
// ----------------------------------------------------------------------------
int SoftwareRasterizer::Rasterize(int iThreadBin, int iStartY, int iEndY)
{
  float zNear, zFar;
  _Scene.GetCamera().GetZNearFar(zNear, zFar);
  std::uint64_t maskedTested = 0;
  std::uint64_t maskedRejected = 0;

  for (unsigned int i = 0; i < _NbJobs; ++i)
  {
    for (size_t j = 0; j < _RasterTrianglesBuf[i].size(); ++j)
    {
      rd::RasterTriangle& tri = _RasterTrianglesBuf[i][j];
      const MaterialPass materialPass = TriangleMaterialPass(tri);
      if ( ( MaterialPass::Blend == materialPass ) || ( MaterialPass::Transmission == materialPass ) )
        continue;

      // Backface culling
      if (0)
      {
        Vec3 AB(tri._V[1] - tri._V[0]);
        Vec3 AC(tri._V[2] - tri._V[0]);
        Vec3 crossProd = glm::cross(AB, AC);
        if (crossProd.z < 0)
          continue;
      }

      int xMin = std::max(0, std::min(static_cast<int>(std::floorf(tri._BBox._Low.x)), RenderWidth() - 1));
      int yMin = std::max(iStartY, std::min(static_cast<int>(std::floorf(tri._BBox._Low.y)), iEndY - 1));
      int xMax = std::max(0, std::min(static_cast<int>(std::floorf(tri._BBox._High.x)), RenderWidth() - 1));
      int yMax = std::max(iStartY, std::min(static_cast<int>(std::floorf(tri._BBox._High.y)), iEndY - 1));

      for (int y = yMin; y <= yMax; ++y)
      {
        for (int x = xMin; x <= xMax; ++x)
        {
          // Frag coord
          Vec3 coord(x + .5f, y + .5f, 0.f);

          // Barycentric coordinates
          float W[3] = { 0.f };
          bool isIn = MathUtil::EvalBarycentricCoordinates(coord, tri._EdgeA, tri._EdgeB, tri._EdgeC, W);
          if (!isIn)
            continue;

          // Perspective correct Z
          W[0] *= tri._InvW[0];
          W[1] *= tri._InvW[1];
          W[2] *= tri._InvW[2];
          float Z = 1.f / (W[0] + W[1] + W[2]);

          // Interpolate depth in screen space
          W[0] *= Z;
          W[1] *= Z;
          W[2] *= Z;
          coord.z = W[0] * tri._V[0].z + W[1] * tri._V[1].z + W[2] * tri._V[2].z;

          if ( MaterialPass::Mask == materialPass )
          {
            maskedTested++;
            const Material & material = _Scene.GetMaterials()[tri._MatID];
            if ( ResolveFragmentOpacity(tri, W) < material._AlphaCutoff )
            {
              maskedRejected++;
              continue;
            }
          }

          // Depth test
          unsigned int pixelIndex = x + RenderWidth() * y;
          if (_Settings._WBuffer)
          {
            if (Z > _ImageBuffer._DepthBuffer[x + RenderWidth() * y] || (Z < zNear))
              continue;
            _ImageBuffer._DepthBuffer[pixelIndex] = Z;
          }
          else
          {
            if (coord.z > _ImageBuffer._DepthBuffer[x + RenderWidth() * y] || (coord.z < -1.f))
              continue;
            _ImageBuffer._DepthBuffer[pixelIndex] = coord.z;
          }

          // Setup fragment
          rd::Fragment frag;
          frag._FragCoords = coord;
          frag._PixelCoords.x = x;
          frag._PixelCoords.y = y;
          frag._RasterTriIdx.x = i;
          frag._RasterTriIdx.y = static_cast<int>(j);
          frag._Weights[0] = W[0];
          frag._Weights[1] = W[1];
          frag._Weights[2] = W[2];

          _Fragments[iThreadBin].push_back(frag);
        }
      }
    }
  }

  _MaskedTestedBuf[iThreadBin] = maskedTested;
  _MaskedRejectedBuf[iThreadBin] = maskedRejected;
  return 0;
}

// ----------------------------------------------------------------------------
// Rasterize
// ----------------------------------------------------------------------------
int SoftwareRasterizer::Rasterize(rd::Tile& ioTile)
{
  float zNear, zFar;
  _Scene.GetCamera().GetZNearFar(zNear, zFar);

  for (unsigned int i = 0; i < _NbJobs; ++i)
  {
    for (size_t j = 0; j < ioTile._RasterTrisBins[i].size(); ++j)
    {
      const rd::RasterTriangle * tri = ioTile._RasterTrisBins[i][j];
      if (!tri)
        continue;
      const MaterialPass materialPass = TriangleMaterialPass(*tri);
      if ( ( MaterialPass::Blend == materialPass ) || ( MaterialPass::Transmission == materialPass ) )
        continue;

      int startX = std::max(ioTile._X, static_cast<int>(std::floor(tri->_BBox._Low.x)));
      int endX = std::min(ioTile._X + ioTile._Width - 1, static_cast<int>(std::ceil(tri->_BBox._High.x)));
      int startY = std::max(ioTile._Y, static_cast<int>(std::floor(tri->_BBox._Low.y)));
      int endY = std::min(ioTile._Y + ioTile._Height - 1, static_cast<int>(std::ceil(tri->_BBox._High.y)));

      for (int y = startY; y <= endY; ++y)
      {
        for (int x = startX; x <= endX; ++x)
        {
          // Frag coord
          Vec3 coord(x + .5f, y + .5f, 0.f);

          // Barycentric coordinates
          float W[3] = { 0.f };
          bool isIn = MathUtil::EvalBarycentricCoordinates(coord, tri->_EdgeA, tri->_EdgeB, tri->_EdgeC, W);
          if (!isIn)
            continue;

          // Perspective correct Z
          W[0] *= tri->_InvW[0];
          W[1] *= tri->_InvW[1];
          W[2] *= tri->_InvW[2];
          float Z = 1.f / (W[0] + W[1] + W[2]);

          // Interpolate depth in screen space
          W[0] *= Z;
          W[1] *= Z;
          W[2] *= Z;
          coord.z = W[0] * tri->_V[0].z + W[1] * tri->_V[1].z + W[2] * tri->_V[2].z;

          if ( MaterialPass::Mask == materialPass )
          {
            ioTile._MaskedTested++;
            const Material & material = _Scene.GetMaterials()[tri->_MatID];
            if ( ResolveFragmentOpacity(*tri, W) < material._AlphaCutoff )
            {
              ioTile._MaskedRejected++;
              continue;
            }
          }

          // Depth test
          unsigned int localX = x - ioTile._X;
          unsigned int localY = y - ioTile._Y;
          unsigned int localPixelIndex = localY * ioTile._Width + localX;
          if (_Settings._WBuffer)
          {
            if ((Z > ioTile._LocalFB._DepthBuffer[localPixelIndex]) || (Z < zNear))
              continue;
            ioTile._LocalFB._DepthBuffer[localPixelIndex] = Z;
          }
          else
          {
            if ((coord.z > ioTile._LocalFB._DepthBuffer[localPixelIndex]) || (coord.z < -1.f))
              continue;
            ioTile._LocalFB._DepthBuffer[localPixelIndex] = coord.z;
          }        

          ioTile._DepthWins++;
          if ( _EnableCompactHits )
          {
            rd::CompactHit & hit = ioTile._CompactHits[localPixelIndex];
            if ( ioTile._CompactHitGenerations[localPixelIndex] != ioTile._CompactGeneration )
            {
              ioTile._CompactHitGenerations[localPixelIndex] = ioTile._CompactGeneration;
              ioTile._CoveredIndices.push_back(localPixelIndex);
              ioTile._CoveredCount++;
            }
            hit._Triangle = tri;
            hit._Depth = coord.z;
            hit._Weights[0] = W[0];
            hit._Weights[1] = W[1];
            hit._Weights[2] = W[2];
          }
          else
          {
            if ( !ioTile._CoveredPixels[localPixelIndex] )
              ioTile._CoveredCount++;
            ioTile._CoveredPixels[localPixelIndex] = true;
            rd::Fragment & frag = ioTile._Fragments[localPixelIndex];
            frag._FragCoords = coord;
            frag._RasterTriIdx.x = i;
            frag._RasterTriIdx.y = static_cast<int>(j);
            frag._Weights[0] = W[0];
            frag._Weights[1] = W[1];
            frag._Weights[2] = W[2];
          }
        }
      }
    }
  }

  return 0;
}

// ----------------------------------------------------------------------------
// TriangleMaterialPass
// ----------------------------------------------------------------------------
MaterialPass SoftwareRasterizer::TriangleMaterialPass( const rd::RasterTriangle & iTriangle ) const
{
  const std::vector<Material> & materials = _Scene.GetMaterials();
  if ( ( iTriangle._MatID < 0 ) || ( iTriangle._MatID >= static_cast<int>(materials.size()) ) )
    return MaterialPass::Opaque;
  return ClassifyMaterialPass(materials[iTriangle._MatID]);
}

// ----------------------------------------------------------------------------
// ResolveFragmentOpacity
// ----------------------------------------------------------------------------
float SoftwareRasterizer::ResolveFragmentOpacity( const rd::RasterTriangle & iTriangle, const float iWeights[3] ) const
{
  const std::vector<Material> & materials = _Scene.GetMaterials();
  if ( ( iTriangle._MatID < 0 ) || ( iTriangle._MatID >= static_cast<int>(materials.size()) ) )
    return 1.f;

  rd::Varying varying;
  rd::Varying::Interpolate(_ProjVerticesBuf[iTriangle._Indices[0]]._Attrib,
                           _ProjVerticesBuf[iTriangle._Indices[1]]._Attrib,
                           _ProjVerticesBuf[iTriangle._Indices[2]]._Attrib,
                           iWeights, varying);
  varying._LOD = iTriangle._LOD;
  return ResolveMaterialOpacity(materials[iTriangle._MatID], _Scene.GetTextures(),
                                _Settings._Sampling, varying._UV, varying._LOD);
}

// ----------------------------------------------------------------------------
// RasterizeTransparent
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RasterizeTransparent()
{
  if ( _DebugMode & ( (int)RasterDebugModes::DepthBuffer | (int)RasterDebugModes::Normals ) )
    return 0;

  if ( TiledRendering() )
  {
    for ( unsigned int i = 0; i < _Tiles.size(); ++i )
      JobSystem::Get().Execute([this, i]() { this->RasterizeTransparent(_Tiles[i]); });
    JobSystem::Get().Wait();
    _Stats._TileJobs += _Tiles.size();
    for ( const rd::Tile & tile : _Tiles )
    {
      _Stats._TransparentHitsGenerated += tile._TransparentHits.size();
      _Stats._TransparentHitBufferBytes += tile._TransparentHits.capacity() * sizeof(rd::TransparentHit);
      for ( const rd::TransparentHit & hit : tile._TransparentHits )
      {
        if ( MaterialPass::Transmission == hit._MaterialPass )
          _Stats._TransmissionHitsGenerated++;
        else
          _Stats._BlendHitsGenerated++;
      }
    }
  }
  else
  {
    const int height = RenderHeight();
    for ( unsigned int i = 0; i < _NbJobs; ++i )
    {
      _TransparentFragments[i].clear();
      const int startY = (height / _NbJobs) * i;
      const int endY = ( i == _NbJobs - 1 ) ? height : startY + height / _NbJobs;
      if ( startY < endY )
        JobSystem::Get().Execute([this, i, startY, endY]() { this->RasterizeTransparent(i, startY, endY); });
    }
    JobSystem::Get().Wait();
    for ( const auto & hits : _TransparentFragments )
    {
      _Stats._TransparentHitsGenerated += hits.size();
      _Stats._TransparentHitBufferBytes += hits.capacity() * sizeof(rd::TransparentHit);
      for ( const rd::TransparentHit & hit : hits )
      {
        if ( MaterialPass::Transmission == hit._MaterialPass )
          _Stats._TransmissionHitsGenerated++;
        else
          _Stats._BlendHitsGenerated++;
      }
    }
  }
  return 0;
}

// ----------------------------------------------------------------------------
// RasterizeTransparent
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RasterizeTransparent(int iThreadBin, int iStartY, int iEndY)
{
  float zNear, zFar;
  _Scene.GetCamera().GetZNearFar(zNear, zFar);
  std::vector<rd::TransparentHit> & hits = _TransparentFragments[iThreadBin];

  for ( unsigned int bin = 0; bin < _NbJobs; ++bin )
  {
    for ( rd::RasterTriangle & tri : _RasterTrianglesBuf[bin] )
    {
      const MaterialPass materialPass = TriangleMaterialPass(tri);
      if ( ( MaterialPass::Blend != materialPass ) && ( MaterialPass::Transmission != materialPass ) )
        continue;
      const int xMin = std::max(0, std::min(static_cast<int>(std::floor(tri._BBox._Low.x)), RenderWidth() - 1));
      const int yMin = std::max(iStartY, std::min(static_cast<int>(std::floor(tri._BBox._Low.y)), iEndY - 1));
      const int xMax = std::max(0, std::min(static_cast<int>(std::ceil(tri._BBox._High.x)), RenderWidth() - 1));
      const int yMax = std::max(iStartY, std::min(static_cast<int>(std::ceil(tri._BBox._High.y)), iEndY - 1));

      for ( int y = yMin; y <= yMax; ++y )
      {
        for ( int x = xMin; x <= xMax; ++x )
        {
          Vec3 coord(x + .5f, y + .5f, 0.f);
          float weights[3] = { 0.f, 0.f, 0.f };
          if ( !MathUtil::EvalBarycentricCoordinates(coord, tri._EdgeA, tri._EdgeB, tri._EdgeC, weights) )
            continue;
          weights[0] *= tri._InvW[0];
          weights[1] *= tri._InvW[1];
          weights[2] *= tri._InvW[2];
          const float depth = 1.f / ( weights[0] + weights[1] + weights[2] );
          weights[0] *= depth;
          weights[1] *= depth;
          weights[2] *= depth;
          const float fragmentDepth = weights[0] * tri._V[0].z + weights[1] * tri._V[1].z + weights[2] * tri._V[2].z;
          const unsigned int pixelIndex = x + RenderWidth() * y;
          if ( _Settings._WBuffer )
          {
            if ( ( depth > _ImageBuffer._DepthBuffer[pixelIndex] ) || ( depth < zNear ) )
              continue;
          }
          else if ( ( fragmentDepth > _ImageBuffer._DepthBuffer[pixelIndex] ) || ( fragmentDepth < -1.f ) )
            continue;
          if ( ( MaterialPass::Blend == materialPass ) && ( ResolveFragmentOpacity(tri, weights) <= 0.f ) )
            continue;

          rd::TransparentHit hit;
          hit._Triangle = &tri;
          hit._PixelIndex = pixelIndex;
          hit._Depth = _Settings._WBuffer ? depth : fragmentDepth;
          hit._FragmentDepth = fragmentDepth;
          hit._MaterialPass = materialPass;
          std::copy(weights, weights + 3, hit._Weights);
          hits.push_back(hit);
        }
      }
    }
  }
  return 0;
}

// ----------------------------------------------------------------------------
// RasterizeTransparent
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RasterizeTransparent(rd::Tile& ioTile)
{
  float zNear, zFar;
  _Scene.GetCamera().GetZNearFar(zNear, zFar);
  std::vector<rd::TransparentHit> & hits = ioTile._TransparentHits;

  for ( unsigned int bin = 0; bin < _NbJobs; ++bin )
  {
    for ( const rd::RasterTriangle * tri : ioTile._RasterTrisBins[bin] )
    {
      if ( !tri )
        continue;
      const MaterialPass materialPass = TriangleMaterialPass(*tri);
      if ( ( MaterialPass::Blend != materialPass ) && ( MaterialPass::Transmission != materialPass ) )
        continue;
      const int xMin = std::max(ioTile._X, static_cast<int>(std::floor(tri->_BBox._Low.x)));
      const int yMin = std::max(ioTile._Y, static_cast<int>(std::floor(tri->_BBox._Low.y)));
      const int xMax = std::min(ioTile._X + ioTile._Width - 1, static_cast<int>(std::ceil(tri->_BBox._High.x)));
      const int yMax = std::min(ioTile._Y + ioTile._Height - 1, static_cast<int>(std::ceil(tri->_BBox._High.y)));

      for ( int y = yMin; y <= yMax; ++y )
      {
        for ( int x = xMin; x <= xMax; ++x )
        {
          Vec3 coord(x + .5f, y + .5f, 0.f);
          float weights[3] = { 0.f, 0.f, 0.f };
          if ( !MathUtil::EvalBarycentricCoordinates(coord, tri->_EdgeA, tri->_EdgeB, tri->_EdgeC, weights) )
            continue;
          weights[0] *= tri->_InvW[0];
          weights[1] *= tri->_InvW[1];
          weights[2] *= tri->_InvW[2];
          const float depth = 1.f / ( weights[0] + weights[1] + weights[2] );
          weights[0] *= depth;
          weights[1] *= depth;
          weights[2] *= depth;
          const float fragmentDepth = weights[0] * tri->_V[0].z + weights[1] * tri->_V[1].z + weights[2] * tri->_V[2].z;
          const unsigned int localPixelIndex = ( y - ioTile._Y ) * ioTile._Width + x - ioTile._X;
          if ( _Settings._WBuffer )
          {
            if ( ( depth > ioTile._LocalFB._DepthBuffer[localPixelIndex] ) || ( depth < zNear ) )
              continue;
          }
          else if ( ( fragmentDepth > ioTile._LocalFB._DepthBuffer[localPixelIndex] ) || ( fragmentDepth < -1.f ) )
            continue;
          if ( ( MaterialPass::Blend == materialPass ) && ( ResolveFragmentOpacity(*tri, weights) <= 0.f ) )
            continue;

          rd::TransparentHit hit;
          hit._Triangle = tri;
          hit._PixelIndex = localPixelIndex;
          hit._Depth = _Settings._WBuffer ? depth : fragmentDepth;
          hit._FragmentDepth = fragmentDepth;
          hit._MaterialPass = materialPass;
          std::copy(weights, weights + 3, hit._Weights);
          hits.push_back(hit);
        }
      }
    }
  }
  return 0;
}

#ifdef SIMD_AVX2
// ----------------------------------------------------------------------------
// RasterizeAVX2
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RasterizeAVX2(rd::Tile& ioTile)
{
  float zNear, zFar;
  _Scene.GetCamera().GetZNearFar(zNear, zFar);

  for (unsigned int i = 0; i < _NbJobs; ++i)
  {
    for (size_t j = 0; j < ioTile._RasterTrisBins[i].size(); ++j)
    {
      const rd::RasterTriangle * tri = ioTile._RasterTrisBins[i][j];
      if (!tri)
        continue;
      const MaterialPass materialPass = TriangleMaterialPass(*tri);
      if ( ( MaterialPass::Blend == materialPass ) || ( MaterialPass::Transmission == materialPass ) )
        continue;

      int startX = std::max(ioTile._X, static_cast<int>(std::floor(tri->_BBox._Low.x)));
      int endX = std::min(ioTile._X + ioTile._Width - 1, static_cast<int>(std::ceil(tri->_BBox._High.x)));
      int startY = std::max(ioTile._Y, static_cast<int>(std::floor(tri->_BBox._Low.y)));
      int endY = std::min(ioTile._Y + ioTile._Height - 1, static_cast<int>(std::ceil(tri->_BBox._High.y)));

      __m256 invZ0 = _mm256_set1_ps(tri->_InvW[0]);
      __m256 invZ1 = _mm256_set1_ps(tri->_InvW[1]);
      __m256 invZ2 = _mm256_set1_ps(tri->_InvW[2]);

      __m256 v0z = _mm256_set1_ps(tri->_V[0].z);
      __m256 v1z = _mm256_set1_ps(tri->_V[1].z);
      __m256 v2z = _mm256_set1_ps(tri->_V[2].z);

      // Precompute x_coords for all possible x offsets (0..7)
      alignas(32) float x_offsets[8] = {0.5f, 1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f, 7.5f};

      for (int y = startY; y <= endY; ++y)
      {
        __m256 y_coord = _mm256_set1_ps(y + 0.5f);

        unsigned int localY = y - ioTile._Y;

        for (int x = startX; x <= endX; x += 8)
        {
          unsigned int localX = x - ioTile._X;
          unsigned int localPixelIndex = localY * ioTile._Width + localX;

          // Use aligned load for x_coords
          __m256 x_coords = _mm256_add_ps(_mm256_set1_ps((float)x), _mm256_load_ps(x_offsets));

          // Compute barycentric coordinates
          __m256 Weights[3];
          __m256 mask = SIMDUtils::EvalBarycentricCoordinatesAVX2(x_coords, y_coord, tri->_EdgeA, tri->_EdgeB, tri->_EdgeC, Weights);

          // Perspective correct Z
          Weights[0] = _mm256_mul_ps(Weights[0], invZ0);
          Weights[1] = _mm256_mul_ps(Weights[1], invZ1);
          Weights[2] = _mm256_mul_ps(Weights[2], invZ2);

          __m256 invDepths = _mm256_add_ps(_mm256_add_ps(Weights[0], Weights[1]), Weights[2]);
          __m256 depths = _mm256_div_ps(_mm256_set1_ps(1.0f), invDepths);

          // Interpolate depth in screen space
          Weights[0] = _mm256_mul_ps(Weights[0], depths);
          Weights[1] = _mm256_mul_ps(Weights[1], depths);
          Weights[2] = _mm256_mul_ps(Weights[2], depths);

          __m256 z_coord;
          SIMDUtils::InterpolateAVX2(v0z, v1z, v2z, Weights, z_coord);

          // Depth test
          __m256 depthBuf;
          if ( (endX - x + 1) >= 8 )
            depthBuf = _mm256_loadu_ps(&ioTile._LocalFB._DepthBuffer[localPixelIndex]); // Use aligned AVX load directly
          else
          {
            SIMD_ALIGN64 float DepthBuffer[8] = { 0. };
            memcpy(DepthBuffer, &ioTile._LocalFB._DepthBuffer[localPixelIndex], (endX - x + 1) * sizeof(float)); // Fallback for partial tiles
            depthBuf = _mm256_load_ps(DepthBuffer);
          }

          __m256 depthmask;
          if ( _Settings._WBuffer )
            depthmask = _mm256_cmp_ps(depths, depthBuf, _CMP_LE_OQ);
          else
            depthmask = _mm256_cmp_ps(z_coord, depthBuf, _CMP_LE_OQ);
          mask = _mm256_and_ps(mask, depthmask);

          int activeMask = _mm256_movemask_ps(mask);
          for (int k = 0; (k < 8) && ((x + k) <= endX); ++k)
          {
            if ( !(activeMask & (1 << k)) )
              continue;

            float depth = depths.m256_f32[k];
            float z = z_coord.m256_f32[k];

            float weights[3] = { Weights[0].m256_f32[k], Weights[1].m256_f32[k], Weights[2].m256_f32[k] };
            if ( MaterialPass::Mask == materialPass )
            {
              ioTile._MaskedTested++;
              const Material & material = _Scene.GetMaterials()[tri->_MatID];
              if ( ResolveFragmentOpacity(*tri, weights) < material._AlphaCutoff )
              {
                ioTile._MaskedRejected++;
                continue;
              }
            }

            ioTile._LocalFB._DepthBuffer[localPixelIndex + k] = ( _Settings._WBuffer ) ? ( depth ) : ( z );
            ioTile._DepthWins++;
            const unsigned int hitIndex = localPixelIndex + k;
            if ( _EnableCompactHits )
            {
              rd::CompactHit & hit = ioTile._CompactHits[hitIndex];
              if ( ioTile._CompactHitGenerations[hitIndex] != ioTile._CompactGeneration )
              {
                ioTile._CompactHitGenerations[hitIndex] = ioTile._CompactGeneration;
                ioTile._CoveredIndices.push_back(hitIndex);
                ioTile._CoveredCount++;
              }
              hit._Triangle = tri;
              hit._Depth = z;
              hit._Weights[0] = Weights[0].m256_f32[k];
              hit._Weights[1] = Weights[1].m256_f32[k];
              hit._Weights[2] = Weights[2].m256_f32[k];
            }
            else
            {
              if ( !ioTile._CoveredPixels[hitIndex] )
                ioTile._CoveredCount++;
              ioTile._CoveredPixels[hitIndex] = true;
              rd::Fragment & frag = ioTile._Fragments[hitIndex];
              frag._FragCoords = Vec3(x + k + .5f, y + .5f, z);
              frag._RasterTriIdx = Vec2i(i, j);
              frag._Weights[0] = Weights[0].m256_f32[k];
              frag._Weights[1] = Weights[1].m256_f32[k];
              frag._Weights[2] = Weights[2].m256_f32[k];
            }
          }
        }
      }
    }
  }

  return 0;
}
#endif // SIMD_AVX2

#ifdef SIMD_ARM_NEON
// ----------------------------------------------------------------------------
// RasterizeARM
// ----------------------------------------------------------------------------
int SoftwareRasterizer::RasterizeARM(rd::Tile& ioTile)
{
  float zNear, zFar;
  _Scene.GetCamera().GetZNearFar(zNear, zFar);

  const float32x4_t ones = { 1.f, 1.f, 1.f, 1.f };

  for (unsigned int i = 0; i < _NbJobs; ++i)
  {
    for (size_t j = 0; j < ioTile._RasterTrisBins[i].size(); ++j)
    {
      const rd::RasterTriangle * tri = ioTile._RasterTrisBins[i][j];
      if (!tri)
        continue;
      const MaterialPass materialPass = TriangleMaterialPass(*tri);
      if ( ( MaterialPass::Blend == materialPass ) || ( MaterialPass::Transmission == materialPass ) )
        continue;

      int startX = std::max(ioTile._X, static_cast<int>(std::floor(tri->_BBox._Low.x)));
      int endX = std::min(ioTile._X + ioTile._Width - 1, static_cast<int>(std::ceil(tri->_BBox._High.x)));
      int startY = std::max(ioTile._Y, static_cast<int>(std::floor(tri->_BBox._Low.y)));
      int endY = std::min(ioTile._Y + ioTile._Height - 1, static_cast<int>(std::ceil(tri->_BBox._High.y)));

      float32x4_t invZ0 = vdupq_n_f32(tri->_InvW[0]);
      float32x4_t invZ1 = vdupq_n_f32(tri->_InvW[1]);
      float32x4_t invZ2 = vdupq_n_f32(tri->_InvW[2]);

      float32x4_t v0z = vdupq_n_f32(tri->_V[0].z);
      float32x4_t v1z = vdupq_n_f32(tri->_V[1].z);
      float32x4_t v2z = vdupq_n_f32(tri->_V[2].z);

      // Precompute x_coords for all possible x offsets (0..7)
      float32x4_t x_offsets = { 0.5f, 1.5f, 2.5f, 3.5f };

      for (int y = startY; y <= endY; ++y)
      {
        float32x4_t y_coord = vdupq_n_f32(y + 0.5f);

        unsigned int localY = y - ioTile._Y;

        for (int x = startX; x <= endX; x += 4)
        {
          unsigned int localX = x - ioTile._X;
          unsigned int localPixelIndex = localY * ioTile._Width + localX;

          // Use aligned load for x_coords
          float32x4_t x_coords = vaddq_f32(vdupq_n_f32((float)x), x_offsets);

          // Compute barycentric coordinates
          float32x4_t Weights[3];
          uint32x4_t mask = SIMDUtils::EvalBarycentricCoordinatesARM(x_coords, y_coord, tri->_EdgeA, tri->_EdgeB, tri->_EdgeC, Weights);

          // Perspective correct Z
          Weights[0] = vmulq_f32(Weights[0], invZ0);
          Weights[1] = vmulq_f32(Weights[1], invZ1);
          Weights[2] = vmulq_f32(Weights[2], invZ2);

          float32x4_t invDepths = vaddq_f32(vaddq_f32(Weights[0], Weights[1]), Weights[2]);
          float32x4_t depths = vdivq_f32(ones, invDepths);

          // Interpolate depth in screen space
          Weights[0] = vmulq_f32(Weights[0], depths);
          Weights[1] = vmulq_f32(Weights[1], depths);
          Weights[2] = vmulq_f32(Weights[2], depths);

          float32x4_t z_coord;
          SIMDUtils::InterpolateARM(v0z, v1z, v2z, Weights, z_coord);

          // Depth test
          float32x4_t depthBuf;
          if ( (endX - x + 1) >= 4 )
            depthBuf = vld1q_f32(&ioTile._LocalFB._DepthBuffer[localPixelIndex]); // Use aligned SIMD load directly
          else
          {
            SIMD_ALIGN64 float DepthBuffer[4] = { 0. };
            memcpy(DepthBuffer, &ioTile._LocalFB._DepthBuffer[localPixelIndex], (endX - x + 1) * sizeof(float)); // Fallback for partial tiles
            depthBuf = vld1q_f32(DepthBuffer);
          }

          uint32x4_t depthmask;
          if ( _Settings._WBuffer )
            depthmask = vcleq_f32(depths, depthBuf);
          else
            depthmask = vcleq_f32(z_coord, depthBuf);
          mask = vandq_u32(mask, depthmask);

          for (int k = 0; (k < 4) && ((x + k) <= endX); ++k)
          {
            if ( !SIMDUtils::GetVectorElement(mask, k) )
              continue;

            float depth = SIMDUtils::GetVectorElement(depths, k);
            float z = SIMDUtils::GetVectorElement(z_coord, k);

            float weights[3] = {
              SIMDUtils::GetVectorElement(Weights[0], k),
              SIMDUtils::GetVectorElement(Weights[1], k),
              SIMDUtils::GetVectorElement(Weights[2], k)
            };
            if ( MaterialPass::Mask == materialPass )
            {
              ioTile._MaskedTested++;
              const Material & material = _Scene.GetMaterials()[tri->_MatID];
              if ( ResolveFragmentOpacity(*tri, weights) < material._AlphaCutoff )
              {
                ioTile._MaskedRejected++;
                continue;
              }
            }

            ioTile._LocalFB._DepthBuffer[localPixelIndex + k] = ( _Settings._WBuffer ) ? ( depth ) : ( z );
            ioTile._DepthWins++;
            const unsigned int hitIndex = localPixelIndex + k;
            if ( _EnableCompactHits )
            {
              rd::CompactHit & hit = ioTile._CompactHits[hitIndex];
              if ( ioTile._CompactHitGenerations[hitIndex] != ioTile._CompactGeneration )
              {
                ioTile._CompactHitGenerations[hitIndex] = ioTile._CompactGeneration;
                ioTile._CoveredIndices.push_back(hitIndex);
                ioTile._CoveredCount++;
              }
              hit._Triangle = tri;
              hit._Depth = z;
              hit._Weights[0] = SIMDUtils::GetVectorElement(Weights[0], k);
              hit._Weights[1] = SIMDUtils::GetVectorElement(Weights[1], k);
              hit._Weights[2] = SIMDUtils::GetVectorElement(Weights[2], k);
            }
            else
            {
              if ( !ioTile._CoveredPixels[hitIndex] )
                ioTile._CoveredCount++;
              ioTile._CoveredPixels[hitIndex] = true;
              rd::Fragment & frag = ioTile._Fragments[hitIndex];
              frag._FragCoords = Vec3(x + k + .5f, y + .5f, z);
              frag._RasterTriIdx = Vec2i(i, j);
              frag._Weights[0] = SIMDUtils::GetVectorElement(Weights[0], k);
              frag._Weights[1] = SIMDUtils::GetVectorElement(Weights[1], k);
              frag._Weights[2] = SIMDUtils::GetVectorElement(Weights[2], k);
            }
          }
        }
      }
    }
  }

  return 0;
}
#endif // SIMD_ARM_NEON

// ----------------------------------------------------------------------------
// ProcessFragments
// ----------------------------------------------------------------------------
int SoftwareRasterizer::ProcessFragments()
{
  rd::DefaultUniform uniforms;
  uniforms._CameraPos = _Scene.GetCamera().GetPos();
  uniforms._CameraForward = _Scene.GetCamera().GetForward();
  uniforms._Orthographic = _Scene.GetCamera().IsOrthographic();
  uniforms._Sampling = _Settings._Sampling;
  uniforms._Materials = &_Scene.GetMaterials();
  uniforms._Textures = &_Scene.GetTextures();
  if ( _Settings._SkyAtmosphere.IsAtmosphereActive() )
  {
    uniforms._SkyAtmosphere = &_Settings._SkyAtmosphere;
    uniforms._SkyHorizonHaze = EvaluateCpuHorizonHazeColor(_Settings._SkyAtmosphere);
    if ( _Settings._SkyAtmosphere._DriveSunLight )
      uniforms._Lights.push_back(BuildAtmosphereSunLight(_Settings._SkyAtmosphere, uniforms._CameraPos.y));
  }
  for (int i = 0; i < _Scene.GetNbLights(); ++i)
    uniforms._Lights.push_back(*_Scene.GetLight(i));

  if (TiledRendering())
  {
    const auto processTiles = [this, &uniforms](unsigned int iBegin, unsigned int iEnd) {
      for ( unsigned int i = iBegin; i < iEnd; ++i )
      {
        if ( _Tiles[i]._Fragments.size() )
          this->ProcessFragments(_Tiles[i], uniforms);
        else
          this->CopyTileToMainBuffer(_Tiles[i]);
      }
    };
    for ( unsigned int i = 0; i < _Tiles.size(); ++i )
      JobSystem::Get().Execute([&processTiles, i]() { processTiles(i, i + 1); });
    JobSystem::Get().Wait();
    _Stats._TileJobs += _Tiles.size();
    for ( const auto & tile : _Tiles )
    {
      _Stats._ShadedPixels += tile._ShadedCount;
    }
  }
  else
  {
    for (unsigned int i = 0; i < _NbJobs; ++i)
    {
      if ( _Fragments[i].size() )
        JobSystem::Get().Execute([this, i, uniforms]() {
          this->ProcessFragments(i, uniforms);
        });
    }
    JobSystem::Get().Wait();
  }

  return 0;
}

// ----------------------------------------------------------------------------
// ProcessTransparentFragments
// ----------------------------------------------------------------------------
int SoftwareRasterizer::ProcessTransparentFragments()
{
  rd::DefaultUniform uniforms;
  uniforms._CameraPos = _Scene.GetCamera().GetPos();
  uniforms._CameraForward = _Scene.GetCamera().GetForward();
  uniforms._Orthographic = _Scene.GetCamera().IsOrthographic();
  uniforms._Sampling = _Settings._Sampling;
  uniforms._Materials = &_Scene.GetMaterials();
  uniforms._Textures = &_Scene.GetTextures();
  uniforms._EnvMap = &_Scene.GetEnvMap();
  uniforms._EnvMapRotation = _Settings._SkyBoxRotation;
  uniforms._SpecularIBLIntensity = _Settings._SpecularIBLIntensity;
  uniforms._SpecularIBLMaxRoughness = _Settings._SpecularIBLMaxRoughness;
  uniforms._EnableEnvMap = _Settings._EnableSkybox && ( _Scene.GetEnvMap().IsInitialized() || _Settings._SkyAtmosphere.IsAtmosphereActive() );
  if ( _Settings._SkyAtmosphere.IsAtmosphereActive() )
  {
    uniforms._SkyAtmosphere = &_Settings._SkyAtmosphere;
    uniforms._SkyHorizonHaze = EvaluateCpuHorizonHazeColor(_Settings._SkyAtmosphere);
    if ( _Settings._SkyAtmosphere._DriveSunLight )
      uniforms._Lights.push_back(BuildAtmosphereSunLight(_Settings._SkyAtmosphere, uniforms._CameraPos.y));
  }
  for ( int i = 0; i < _Scene.GetNbLights(); ++i )
    uniforms._Lights.push_back(*_Scene.GetLight(i));

  if ( TiledRendering() )
  {
    for ( unsigned int i = 0; i < _Tiles.size(); ++i )
    {
      if ( !_Tiles[i]._TransparentHits.empty() )
        JobSystem::Get().Execute([this, &uniforms, i]() {
          this->ProcessTransparentFragments(_Tiles[i]._TransparentHits, uniforms, &_Tiles[i]);
        });
    }
  }
  else
  {
    for ( unsigned int i = 0; i < _TransparentFragments.size(); ++i )
    {
      if ( !_TransparentFragments[i].empty() )
        JobSystem::Get().Execute([this, &uniforms, i]() {
          this->ProcessTransparentFragments(_TransparentFragments[i], uniforms, nullptr);
        });
    }
  }
  JobSystem::Get().Wait();

  std::uint64_t transparentPixels = 0;
  std::uint64_t maxLayers = 0;
  if ( TiledRendering() )
  {
    for ( const rd::Tile & tile : _Tiles )
    {
      _Stats._TransparentHitsShaded += tile._TransparentShaded;
      if ( !tile._TransparentHits.empty() )
      {
        unsigned int previousPixel = std::numeric_limits<unsigned int>::max();
        std::uint64_t layers = 0;
        for ( const rd::TransparentHit & hit : tile._TransparentHits )
        {
          if ( hit._PixelIndex != previousPixel )
          {
            if ( layers )
              maxLayers = std::max(maxLayers, layers);
            transparentPixels++;
            previousPixel = hit._PixelIndex;
            layers = 1;
          }
          else
            layers++;
        }
        maxLayers = std::max(maxLayers, layers);
      }
    }
  }
  else
  {
    for ( const auto & hits : _TransparentFragments )
    {
      _Stats._TransparentHitsShaded += hits.size();
      unsigned int previousPixel = std::numeric_limits<unsigned int>::max();
      std::uint64_t layers = 0;
      for ( const rd::TransparentHit & hit : hits )
      {
        if ( hit._PixelIndex != previousPixel )
        {
          if ( layers )
            maxLayers = std::max(maxLayers, layers);
          transparentPixels++;
          previousPixel = hit._PixelIndex;
          layers = 1;
        }
        else
          layers++;
      }
      maxLayers = std::max(maxLayers, layers);
    }
  }
  _Stats._TransparentPixels = transparentPixels;
  _Stats._MaxTransparentLayers = maxLayers;
  _Stats._AverageTransparentLayers = transparentPixels
    ? static_cast<double>(_Stats._TransparentHitsShaded) / transparentPixels : 0.;
  return 0;
}

// ----------------------------------------------------------------------------
// ProcessTransparentFragments
// ----------------------------------------------------------------------------
void SoftwareRasterizer::ProcessTransparentFragments(std::vector<rd::TransparentHit> & ioHits,
                                                      const rd::DefaultUniform & iUniforms,
                                                      rd::Tile * ioTile)
{
  std::sort(ioHits.begin(), ioHits.end(), [](const rd::TransparentHit & iLhs, const rd::TransparentHit & iRhs) {
    if ( iLhs._PixelIndex != iRhs._PixelIndex )
      return iLhs._PixelIndex < iRhs._PixelIndex;
    if ( iLhs._Depth != iRhs._Depth )
      return iLhs._Depth > iRhs._Depth;
    return std::less<const rd::RasterTriangle *>()(iLhs._Triangle, iRhs._Triangle);
  });

  std::unique_ptr<SoftwareFragmentShader> fragmentShader;
  if ( ShadingType::PBR == _Settings._ShadingType )
    fragmentShader = std::make_unique<PBRFragmentShader>(iUniforms);
  else
    fragmentShader = std::make_unique<BlinnPhongFragmentShader>(iUniforms);

  const bool renderWires = _DebugMode & (int)RasterDebugModes::Wires;
  std::unique_ptr<WireFrameFragmentShader> wireShader;
  if ( renderWires )
    wireShader = std::make_unique<WireFrameFragmentShader>(iUniforms);

  for ( const rd::TransparentHit & hit : ioHits )
  {
    if ( !hit._Triangle )
      continue;
    const unsigned int globalPixelIndex = ioTile
      ? ioTile->_X + hit._PixelIndex % ioTile->_Width + RenderWidth() * ( ioTile->_Y + hit._PixelIndex / ioTile->_Width )
      : hit._PixelIndex;
    rd::Fragment fragment;
    fragment._PixelCoords = Vec2i(globalPixelIndex % RenderWidth(), globalPixelIndex / RenderWidth());
    fragment._FragCoords = Vec3(fragment._PixelCoords.x + .5f, fragment._PixelCoords.y + .5f, hit._FragmentDepth);
    std::copy(hit._Weights, hit._Weights + 3, fragment._Weights);
    rd::Varying::Interpolate(_ProjVerticesBuf[hit._Triangle->_Indices[0]]._Attrib,
                             _ProjVerticesBuf[hit._Triangle->_Indices[1]]._Attrib,
                             _ProjVerticesBuf[hit._Triangle->_Indices[2]]._Attrib,
                             fragment._Weights, fragment._Attrib);
    if ( ShadingType::Flat == _Settings._ShadingType )
      fragment._Attrib._Normal = hit._Triangle->_Normal;
    fragment._Attrib._LOD = hit._Triangle->_LOD;

    TransparentShadingResult source = fragmentShader -> ProcessTransparent(fragment, *hit._Triangle, hit._MaterialPass);
    if ( renderWires )
    {
      const Vec4 wire = wireShader -> Process(fragment, *hit._Triangle);
      source._PremultipliedColor = glm::mix(source._PremultipliedColor, Vec3(wire) * source._Alpha, wire.w);
    }
    const float alpha = MathUtil::Clamp(source._Alpha, 0.f, 1.f);
    const float maxSource = std::max(source._PremultipliedColor.x,
                                     std::max(source._PremultipliedColor.y, source._PremultipliedColor.z));
    if ( ( alpha <= EPSILON ) && ( maxSource <= EPSILON ) )
      continue;
    RGBA8 & destination8 = _ImageBuffer._ColorBuffer[globalPixelIndex];
    const Vec3 destination(destination8._R / 255.f, destination8._G / 255.f, destination8._B / 255.f);
    destination8 = RGBA8(source._PremultipliedColor + destination * ( 1.f - alpha ), 1.f);
    if ( ioTile )
      ioTile -> _TransparentShaded++;
  }
}

// ----------------------------------------------------------------------------
// ProcessFragments
// ----------------------------------------------------------------------------
void SoftwareRasterizer::ProcessFragments(int iThreadBin,
                                          const RasterData::DefaultUniform& iUniforms)
{
  std::unique_ptr<SoftwareFragmentShader> ownedFragmentShader;
  if (_DebugMode & (int)RasterDebugModes::DepthBuffer)
    ownedFragmentShader = std::make_unique<DepthFragmentShader>(iUniforms);
  else if (_DebugMode & (int)RasterDebugModes::Normals)
    ownedFragmentShader = std::make_unique<NormalFragmentShader>(iUniforms);
  else if (ShadingType::PBR == _Settings._ShadingType)
    ownedFragmentShader = std::make_unique<PBRFragmentShader>(iUniforms);
  else
    ownedFragmentShader = std::make_unique<BlinnPhongFragmentShader>(iUniforms);
  SoftwareFragmentShader * fragmentShader = ownedFragmentShader.get();

  const bool renderWires = _DebugMode & (int)RasterDebugModes::Wires;
  std::unique_ptr<SoftwareFragmentShader> ownedWireShader;
  SoftwareFragmentShader * wireShaderPtr = nullptr;
  if ( renderWires )
  {
    ownedWireShader = std::make_unique<WireFrameFragmentShader>(iUniforms);
    wireShaderPtr = ownedWireShader.get();
  }

  for ( auto & frag : _Fragments[iThreadBin] ) // From back to front
  {
    // Finalize fragment
    const rd::RasterTriangle & tri = _RasterTrianglesBuf[frag._RasterTriIdx.x][frag._RasterTriIdx.y];

    rd::Varying::Interpolate(_ProjVerticesBuf[tri._Indices[0]]._Attrib, _ProjVerticesBuf[tri._Indices[1]]._Attrib, _ProjVerticesBuf[tri._Indices[2]]._Attrib, frag._Weights, frag._Attrib);
    if (ShadingType::Flat == _Settings._ShadingType)
      frag._Attrib._Normal = tri._Normal;

    frag._Attrib._LOD = tri._LOD;

    // Shade fragment
    Vec4 fragColor = fragmentShader->Process(frag, tri);

    if (renderWires)
    {
      Vec4 wireColor = wireShaderPtr->Process(frag, tri);
      fragColor.x = glm::mix(fragColor.x, wireColor.x, wireColor.w);
      fragColor.y = glm::mix(fragColor.y, wireColor.y, wireColor.w);
      fragColor.z = glm::mix(fragColor.z, wireColor.z, wireColor.w);
    }

    unsigned int pixelIndex = frag._PixelCoords.x + RenderWidth() * frag._PixelCoords.y;
    _ImageBuffer._ColorBuffer[pixelIndex] = fragColor;
  }
}

// ----------------------------------------------------------------------------
// BinTrianglesToTiles
// ----------------------------------------------------------------------------
void SoftwareRasterizer::BinTrianglesToTiles(unsigned int iBufferIndex)
{
  if ((iBufferIndex < 0) || (iBufferIndex >= _NbJobs))
  {
    std::cerr << "Invalid buffer index: " << iBufferIndex << std::endl;
    return;
  }

  for (rd::RasterTriangle& tri : _RasterTrianglesBuf[iBufferIndex])
  {
    float xMin = std::max(0.f, std::min(tri._BBox._Low.x, static_cast<float>(RenderWidth() - 1.f)));
    float yMin = std::max(0.f, std::min(tri._BBox._Low.y, static_cast<float>(RenderHeight() - 1.f)));
    float xMax = std::max(0.f, std::min(tri._BBox._High.x, static_cast<float>(RenderWidth() - 1.f)));
    float yMax = std::max(0.f, std::min(tri._BBox._High.y, static_cast<float>(RenderHeight() - 1.f)));

    int tileXMin = std::max(0, static_cast<int>(xMin / _TileSize));
    int tileYMin = std::max(0, static_cast<int>(yMin / _TileSize));
    int tileXMax = std::min(_TileCountX - 1, static_cast<int>(xMax / _TileSize));
    int tileYMax = std::min(_TileCountY - 1, static_cast<int>(yMax / _TileSize));

    for (int ty = tileYMin; ty <= tileYMax; ++ty)
    {
      for (int tx = tileXMin; tx <= tileXMax; ++tx)
      {
        if ((tx < _TileCountX) && (ty < _TileCountY))
        {
          int tileIndex = ty * _TileCountX + tx;
          rd::Tile& curTile = _Tiles[tileIndex];
          curTile._RasterTrisBins[iBufferIndex].push_back(&tri);
        }
      }
    }
  }
}

// ----------------------------------------------------------------------------
// ProcessFragments
// ----------------------------------------------------------------------------
void SoftwareRasterizer::ProcessFragments(RasterData::Tile& ioTile,
                                          const RasterData::DefaultUniform& iUniforms)
{
  std::unique_ptr<SoftwareFragmentShader> ownedFragmentShader;
  if (_DebugMode & (int)RasterDebugModes::DepthBuffer)
    ownedFragmentShader = std::make_unique<DepthFragmentShader>(iUniforms);
  else if (_DebugMode & (int)RasterDebugModes::Normals)
    ownedFragmentShader = std::make_unique<NormalFragmentShader>(iUniforms);
  else if (ShadingType::PBR == _Settings._ShadingType)
    ownedFragmentShader = std::make_unique<PBRFragmentShader>(iUniforms);
  else
    ownedFragmentShader = std::make_unique<BlinnPhongFragmentShader>(iUniforms);
  SoftwareFragmentShader * fragmentShader = ownedFragmentShader.get();

  const bool renderWires = _DebugMode & (int)RasterDebugModes::Wires;
  std::unique_ptr<SoftwareFragmentShader> ownedWireShader;
  SoftwareFragmentShader * wireShaderPtr = nullptr;
  if ( renderWires )
  {
    ownedWireShader = std::make_unique<WireFrameFragmentShader>(iUniforms);
    wireShaderPtr = ownedWireShader.get();
  }

  const auto shadeFragment = [&](rd::Fragment & ioFragment, const rd::RasterTriangle & iTriangle, unsigned int iPixelIndex) {
    if ( _EnableSIMD )
    {
#if defined(SIMD_AVX2)
      rd::Varying::InterpolateAVX2(_ProjVerticesBuf[iTriangle._Indices[0]]._Attrib, _ProjVerticesBuf[iTriangle._Indices[1]]._Attrib, _ProjVerticesBuf[iTriangle._Indices[2]]._Attrib, ioFragment._Weights, ioFragment._Attrib);
#elif defined (SIMD_ARM_NEON)
      rd::Varying::InterpolateARM(_ProjVerticesBuf[iTriangle._Indices[0]]._Attrib, _ProjVerticesBuf[iTriangle._Indices[1]]._Attrib, _ProjVerticesBuf[iTriangle._Indices[2]]._Attrib, ioFragment._Weights, ioFragment._Attrib);
#else
      rd::Varying::Interpolate(_ProjVerticesBuf[iTriangle._Indices[0]]._Attrib, _ProjVerticesBuf[iTriangle._Indices[1]]._Attrib, _ProjVerticesBuf[iTriangle._Indices[2]]._Attrib, ioFragment._Weights, ioFragment._Attrib);
#endif
    }
    else
      rd::Varying::Interpolate(_ProjVerticesBuf[iTriangle._Indices[0]]._Attrib, _ProjVerticesBuf[iTriangle._Indices[1]]._Attrib, _ProjVerticesBuf[iTriangle._Indices[2]]._Attrib, ioFragment._Weights, ioFragment._Attrib);

    if (ShadingType::Flat == _Settings._ShadingType)
      ioFragment._Attrib._Normal = iTriangle._Normal;

    ioFragment._Attrib._LOD = iTriangle._LOD;

    Vec4 fragColor = fragmentShader->Process(ioFragment, iTriangle);

    if (renderWires)
    {
      Vec4 wireColor = wireShaderPtr->Process(ioFragment, iTriangle);
      fragColor.x = glm::mix(fragColor.x, wireColor.x, wireColor.w);
      fragColor.y = glm::mix(fragColor.y, wireColor.y, wireColor.w);
      fragColor.z = glm::mix(fragColor.z, wireColor.z, wireColor.w);
    }
    if ( _EnableDirectColorWrites && _EnableCompactHits )
    {
      const unsigned int localX = iPixelIndex % ioTile._Width;
      const unsigned int localY = iPixelIndex / ioTile._Width;
      _ImageBuffer._ColorBuffer[ioTile._X + localX + RenderWidth() * (ioTile._Y + localY)] = fragColor;
    }
    else
      ioTile._LocalFB._ColorBuffer[iPixelIndex] = fragColor;
    ioTile._ShadedCount++;
  };

  if ( _EnableCompactHits )
  {
    for ( unsigned int pixelIndex : ioTile._CoveredIndices )
    {
      const rd::CompactHit & hit = ioTile._CompactHits[pixelIndex];
      if ( !hit._Triangle )
        continue;
      const unsigned int localX = pixelIndex % ioTile._Width;
      const unsigned int localY = pixelIndex / ioTile._Width;
      rd::Fragment fragment;
      fragment._PixelCoords = Vec2i(ioTile._X + localX, ioTile._Y + localY);
      fragment._FragCoords = Vec3(fragment._PixelCoords.x + .5f, fragment._PixelCoords.y + .5f, hit._Depth);
      fragment._Weights[0] = hit._Weights[0];
      fragment._Weights[1] = hit._Weights[1];
      fragment._Weights[2] = hit._Weights[2];
      shadeFragment(fragment, *hit._Triangle, pixelIndex);
    }
  }
  else
  {
    for ( rd::Fragment & fragment : ioTile._Fragments )
    {
      const unsigned int pixelIndex = (fragment._PixelCoords.x - ioTile._X) + (fragment._PixelCoords.y - ioTile._Y) * ioTile._Width;
      if ( !ioTile._CoveredPixels[pixelIndex] )
        continue;
      const rd::RasterTriangle * triangle = ioTile._RasterTrisBins[fragment._RasterTriIdx.x][fragment._RasterTriIdx.y];
      if ( triangle )
        shadeFragment(fragment, *triangle, pixelIndex);
    }
  }

  if ( !_EnableDirectColorWrites || !_EnableCompactHits )
    this->CopyTileToMainBuffer(ioTile);
}

}
