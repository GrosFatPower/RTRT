#include "VulkanRenderLabApp.h"

#include <RTRT/Assets/GreyboxPrimitives.h>
#include <RTRT/Assets/Loader.h>
#include <RTRT/Assets/Vfs.h>
#include <RTRT/Gpu/CommandList.h>
#include <RTRT/Gpu/Device.h>
#include <RTRT/Gpu/Swapchain.h>
#include <RTRT/Render/ISoftwarePresenter.h>

#include "EnvMap.h"
#include "Loader.h"
#include "NativeFileDialog.h"
#include "PathUtils.h"
#include "Scene.h"
#include "SoftwareRasterizer.h"
#include "Util.h"
#include "stb_image.h"
#include "stb_image_write.h"

#include "imgui.h"
#include "ImGuizmo.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <thread>

namespace RTRT
{

VulkanRenderLabApp::VulkanRenderLabApp() = default;
VulkanRenderLabApp::~VulkanRenderLabApp() = default;

// ----------------------------------------------------------------------------
// GLFW Drag-and-Drop Callback
// ----------------------------------------------------------------------------

void VulkanRenderLabApp::DropCallback( GLFWwindow * iWindow, int iCount, const char ** iPaths )
{
  auto * self = static_cast<VulkanRenderLabApp *>(glfwGetWindowUserPointer(iWindow));
  if ( !self || ( iCount <= 0 ) || !iPaths )
    return;

  for ( int i = 0; i < iCount; ++i )
  {
    if ( iPaths[i] && iPaths[i][0] )
      self->_PendingDroppedFiles.emplace_back(iPaths[i]);
  }
}

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------

int VulkanRenderLabApp::OnInit( Framework::AppContext & ioContext )
{
  if ( !ioContext._GpuDevice || !ioContext._GpuSwapchain || !ioContext._SlangCompiler )
  {
    std::cerr << "VulkanRenderLabApp::OnInit failed: missing Vulkan context in AppContext." << std::endl;
    return 1;
  }

  const Gpu::Format swapchainFmt = ioContext._GpuSwapchain->GetFormat();
  std::string err;

  auto subRange = [&]( float iStart, float iEnd ) {
    return [&ioContext, iStart, iEnd]( float iLocalPct, const char * iMsg ) {
      ioContext.ReportInitProgress(iStart + ( iEnd - iStart ) * std::clamp(iLocalPct, 0.0f, 1.0f), iMsg);
    };
  };

  ioContext.ReportInitProgress(0.05f, "Initializing GPU scene resources...");
  if ( !_GpuScene.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &err) )
  {
    std::cerr << "VulkanRenderLabApp: GpuScene::Initialize failed: " << err << std::endl;
    return 1;
  }

  ioContext.ReportInitProgress(0.10f, "Initializing ray tracing acceleration...");
  if ( !_Accel.Initialize(*ioContext._GpuDevice, &err) )
  {
    std::cerr << "VulkanRenderLabApp: GpuAccelStruct::Initialize failed: " << err << std::endl;
    return 1;
  }

  if ( !_Deferred.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &err, swapchainFmt, subRange(0.14f, 0.52f)) )
  {
    std::cerr << "VulkanRenderLabApp: DeferredPipeline::Initialize failed: " << err << std::endl;
    return 1;
  }

  if ( !_PathTracer.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &err, swapchainFmt, subRange(0.52f, 0.76f)) )
  {
    std::cerr << "VulkanRenderLabApp: PathTracerPipeline::Initialize failed: " << err << std::endl;
    return 1;
  }

  {
    std::string skyErr;
    if ( !_SkyAtmosphere.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &skyErr) )
      std::cerr << "VulkanRenderLabApp: SkyAtmosphere::Initialize failed: " << skyErr << std::endl;
  }

  ioContext.ReportInitProgress(0.78f, "Compiling utility shaders...");
  if ( !_SoftBlit.InitializeVulkan(*ioContext._GpuDevice, ioContext._SlangCompiler, swapchainFmt, &err) )
  {
    std::cerr << "VulkanRenderLabApp: SoftwareBlitPass::InitializeVulkan failed: " << err << std::endl;
    return 1;
  }

  if ( !_SelectionOutline.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, swapchainFmt, &err) )
  {
    std::cerr << "VulkanRenderLabApp: SelectionOutlinePass::Initialize failed: " << err << std::endl;
    return 1;
  }

  {
    std::string dbgErr;
    if ( !_DebugDraw.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, swapchainFmt, &dbgErr) )
      std::cerr << "VulkanRenderLabApp: DebugDrawPass::Initialize failed: " << dbgErr << std::endl;
  }

  {
    std::string partErr;
    if ( !_Particles.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, Render::ParticleSystem::kDefaultMaxParticles, &partErr) )
      std::cerr << "VulkanRenderLabApp: ParticleSystem::Initialize failed: " << partErr << std::endl;
  }

  ioContext.ReportInitProgress(0.83f, "Initializing upscaler...");
  _Dlss.Initialize(*ioContext._GpuDevice, 0u);

  _HybridSettings._EnableRtShadows       = true;
  _HybridSettings._EnableRtGiReflections = true;
  _HybridSettings._EnableDenoiser        = true;
  _HybridSettings._RtBackend             = Render::RayTraceBackend::Auto;

  _PtSettings._Backend         = Render::RayTraceBackend::Auto;
  _PtSettings._MaxBounces      = 4u;
  _PtSettings._SamplesPerFrame = 1u;

  _SoftNbThreads = std::max(1u, std::thread::hardware_concurrency());

  if ( ioContext._Window )
  {
    glfwSetWindowUserPointer(ioContext._Window.get(), this);
    glfwSetDropCallback(ioContext._Window.get(), &VulkanRenderLabApp::DropCallback);
  }

  ioContext.ReportInitProgress(0.87f, "Scanning scenes & environment maps...");
  _MatPreviewRootDir = PathUtils::GetRepoPath("HumorlessHal/Assets/Environments/Materials");
  DiscoverScenes();
  Framework::EditorPanels::DiscoverEnvMaps(_BgState);

  std::string startupScene = _InitialScenePath;
  if ( startupScene.empty() && ( _CurrentSceneIdx >= 0 ) && ( _CurrentSceneIdx < static_cast<int>(_SceneFiles.size()) ) )
    startupScene = _SceneFiles[static_cast<size_t>(_CurrentSceneIdx)];

  if ( !startupScene.empty() )
  {
    ioContext.ReportInitProgress(0.92f, "Loading startup scene & building BVH...");
    LoadSceneByPath(startupScene);
  }

  return 0;
}

void VulkanRenderLabApp::OnShutdown( Framework::AppContext & ioContext )
{
  if ( ioContext._Window )
    glfwSetDropCallback(ioContext._Window.get(), nullptr);

  if ( ioContext._GpuDevice && ioContext._GpuDevice->IsInitialized() )
  {
    ioContext._GpuDevice->WaitIdle();
    if ( _PendingShotBuf.IsValid() )
    {
      ioContext._GpuDevice->DestroyBuffer(_PendingShotBuf);
      _PendingShotBuf = Gpu::BufferHandle::Invalid();
    }
    if ( _PendingShotTex.IsValid() )
    {
      ioContext._GpuDevice->DestroyTexture(_PendingShotTex);
      _PendingShotTex = Gpu::TextureHandle::Invalid();
    }
  }

  if ( _SoftRasterizer )
  {
    _SoftRasterizer->Done();
    _SoftRasterizer.reset();
  }
  _SoftScene.reset();
  _SoftBlit.Shutdown();

  _Dlss.Shutdown();
  _DebugDraw.Shutdown();
  _SelectionOutline.Shutdown();
  _Particles.Shutdown();
  _SkyAtmosphere.Shutdown();
  _PathTracer.Shutdown();
  _Deferred.Shutdown();
  _Accel.Shutdown();
  _GpuScene.Shutdown();
  _World.Clear();
  _Assets.Clear();
}

// ----------------------------------------------------------------------------
// Scene & Environment Map Loading
// ----------------------------------------------------------------------------

void VulkanRenderLabApp::DiscoverScenes()
{
  _SceneFiles.clear();
  _SceneNames.clear();
  _CurrentSceneIdx = -1;

  std::vector<std::string> rawFiles;
  std::vector<std::string> rawNames;
  const std::string assetDir = PathUtils::GetAssetPath("");
  Util::RetrieveSceneFiles(assetDir, rawFiles, &rawNames);

  std::vector<std::pair<std::string, std::string>> entries;
  entries.reserve(rawNames.size());
  for ( size_t i = 0u; i < rawNames.size() && i < rawFiles.size(); ++i )
    entries.emplace_back(rawNames[i], rawFiles[i]);

  std::error_code ec;
  if ( std::filesystem::exists(assetDir, ec) && std::filesystem::is_directory(assetDir, ec) )
  {
    for ( const auto & de : std::filesystem::directory_iterator(assetDir, ec) )
    {
      if ( !de.is_regular_file(ec) )
        continue;
      const std::string fname = de.path().filename().string();
      std::string lower = fname;
      std::transform(lower.begin(), lower.end(), lower.begin(), []( unsigned char c ) { return static_cast<char>(std::tolower(c)); });
      constexpr const char * kSuffix = ".world.json";
      constexpr size_t kSuffixLen = 11u;
      if ( ( lower.size() >= kSuffixLen ) && ( lower.compare(lower.size() - kSuffixLen, kSuffixLen, kSuffix) == 0 ) )
        entries.emplace_back(fname, de.path().string());
    }
  }

  std::sort(entries.begin(), entries.end(), []( const auto & iA, const auto & iB ) {
    std::string a = iA.first;
    std::string b = iB.first;
    std::transform(a.begin(), a.end(), a.begin(), []( unsigned char c ) { return static_cast<char>(std::tolower(c)); });
    std::transform(b.begin(), b.end(), b.begin(), []( unsigned char c ) { return static_cast<char>(std::tolower(c)); });
    return a < b;
  });

  for ( size_t i = 0u; i < entries.size(); ++i )
  {
    _SceneNames.push_back(entries[i].first);
    _SceneFiles.push_back(entries[i].second);
    if ( entries[i].first == "TexturedBox.scene" )
      _CurrentSceneIdx = static_cast<int>(i);
  }

  if ( ( _CurrentSceneIdx < 0 ) && !_SceneFiles.empty() )
    _CurrentSceneIdx = 0;
}

bool VulkanRenderLabApp::LoadSceneByPath( const std::string & iPath )
{
  if ( iPath.empty() )
    return false;

  std::string resolvedPath = iPath;
  std::error_code ec;
  if ( !std::filesystem::exists(resolvedPath, ec) )
  {
    if ( ( iPath.size() >= 7u ) &&
         ( ( iPath.compare(0u, 7u, "Assets/") == 0 ) || ( iPath.compare(0u, 7u, "Assets\\") == 0 ) ) )
    {
      const std::string candidate = PathUtils::GetAssetPath(iPath.substr(7u));
      if ( std::filesystem::exists(candidate, ec) )
        resolvedPath = candidate;
    }
    else
    {
      const std::string candidate = PathUtils::GetAssetPath(iPath);
      if ( std::filesystem::exists(candidate, ec) )
        resolvedPath = candidate;
    }
  }

  _PathTracer.ResetAccumulation();
  _OidnTriggeredAtCap = false;
  _PrevViewProjValid  = false;
  _MatPreviewActive   = false;
  _MatPreviewEntities.clear();

  if ( _GpuScene.IsInitialized() )
    _GpuScene.ClearScene();

  _World.Clear();
  _Assets.Clear();
  _Extractor.ResetLegacyMapping();
  _EditorWorkspace.SceneEd().SetSelectedEntity(Core::EntityHandle::Invalid());
  _EditorWorkspace.LodEd().OnSceneLoaded();
  _LmbPickArmed = false;

  if ( _SoftRasterizer )
  {
    _SoftRasterizer->Done();
    _SoftRasterizer.reset();
  }
  _SoftScene.reset();
  _SoftExtractor.ResetLegacyMapping();
  _SoftSceneDirty = true;

  RenderSettings loadedSettings;
  if ( !Assets::Loader::LoadScene(resolvedPath, _World, _Assets, loadedSettings) )
  {
    _StatusMessage = "Failed to load scene: " + resolvedPath;
    std::cerr << "VulkanRenderLabApp: " << _StatusMessage << std::endl;
    return false;
  }

  _LegacyLoadSettings        = loadedSettings;
  _Exposure                  = ( loadedSettings._Exposure > 0.0f ) ? loadedSettings._Exposure : 1.0f;
  _ToneMapping               = loadedSettings._ToneMapping;
  _ShowLights                = loadedSettings._ShowLights;
  _BgState._BackgroundColor  = loadedSettings._BackgroundColor;
  _BgState._EnableSkybox     = loadedSettings._EnableSkybox && loadedSettings._EnableBackGround;
  _BgState._SkyRotationDeg   = loadedSettings._SkyBoxRotation;
  _BgState._CurrentEnvMapIdx = -1;
  _BgState._CurrentEnvMapPath.clear();
  if ( !_Assets.EnvMapHandles().empty() )
  {
    _BgState._EnableSkybox = true;
    if ( const Assets::EnvMap * env = _Assets.GetEnvMap(_Assets.EnvMapHandles().back()) )
    {
      _BgState._CurrentEnvMapPath = env->_Name;
      for ( int i = 0; i < static_cast<int>(_BgState._EnvMapNames.size()); ++i )
      {
        if ( _BgState._EnvMapNames[static_cast<size_t>(i)] == std::filesystem::path(env->_Name).filename().string() )
        {
          _BgState._CurrentEnvMapIdx = i;
          break;
        }
      }
    }
  }

  _CurrentScenePath = resolvedPath;

  _World.UpdateTransformHierarchy();
  _World.UpdateSkinning(_Assets, false);

  SyncLoadedCameraAndLights();

  _World.UpdateTransformHierarchy();
  _World.SnapshotPreviousTransforms();

  Render::FramePacket pkt;
  _Extractor.Extract(_World, _Assets, pkt);

  // Full GpuScene + GpuAccelStruct upload (defer CPU Compute BVH when HW RT is active)
  _GpuScene.SyncFromFramePacket(pkt, _Assets, &_World);
  const Framework::LodRuntimeSettings & lodCfg = _EditorWorkspace.LodEd().Settings();
  const uint32_t skinInstCount = _World.SkinInstances().Size();
  Render::SkinnedAccelMode desiredMode = Render::SkinnedAccelMode::FastBindPoseProxy;
  if ( skinInstCount > 0u )
  {
    if ( lodCfg._SkinnedBlasPolicy == Framework::SkinnedBlasPolicy::ExactPosedBlas )
      desiredMode = Render::SkinnedAccelMode::ExactPosedBlas;
    else if ( lodCfg._SkinnedBlasPolicy == Framework::SkinnedBlasPolicy::Auto )
      desiredMode = ( skinInstCount <= lodCfg._AutoCrowdThreshold )
        ? Render::SkinnedAccelMode::ExactPosedBlas
        : Render::SkinnedAccelMode::FastBindPoseProxy;
  }
  _Accel.SetSkinnedAccelMode(desiredMode);
  if ( ( _GpuScene.GetActiveSkinJobCount() > 0u ) && ( desiredMode == Render::SkinnedAccelMode::ExactPosedBlas ) )
    _GpuScene.ExecutePendingSkinningImmediate();
  _Accel.Build(_GpuScene, nullptr, true);

  _NeedFullAccelBuild = false;
  _NeedTlasUpdate     = false;
  _EditorWorkspace.CaptureBaseline(_World, _Assets);
  _StatusMessage      = "Loaded: " + std::filesystem::path(resolvedPath).filename().string();
  return true;
}

bool VulkanRenderLabApp::LoadEnvMapByPath( const std::string & iPath )
{
  if ( iPath.empty() )
    return false;

  RTRT::EnvMap loader;
  if ( !loader.Load(iPath) || !loader.IsInitialized() || !loader.GetRawData() )
  {
    _StatusMessage = "Failed to load HDR envmap: " + iPath;
    return false;
  }

  Assets::EnvMap env;
  env._Name        = std::filesystem::path(iPath).filename().string();
  env._SourcePath  = iPath;
  env._Width       = loader.GetWidth();
  env._Height      = loader.GetHeight();
  env._TotalWeight = loader.GetTotalWeight();
  const size_t pxCount = static_cast<size_t>(env._Width) * static_cast<size_t>(env._Height);
  env._RawRGB.assign(loader.GetRawData(), loader.GetRawData() + pxCount * 3u);
  if ( loader.GetCDF() )
    env._CDF.assign(loader.GetCDF(), loader.GetCDF() + pxCount);

  const Core::EnvMapHandle h = _Assets.AddEnvMap(std::move(env), iPath);
  _Assets.MarkEnvMapDirty(h);

  _BgState._CurrentEnvMapPath = std::filesystem::path(iPath).filename().string();
  _BgState._EnableSkybox      = true;

  if ( _SoftScene )
  {
    _SoftScene->LoadEnvMap(iPath);
    if ( _SoftRasterizer )
      _SoftRasterizer->Notify(DirtyState::SceneEnvMap);
  }

  _PathTracer.ResetAccumulation();
  _OidnTriggeredAtCap = false;
  _StatusMessage      = "Loaded HDR: " + _BgState._CurrentEnvMapPath;
  return true;
}

// ----------------------------------------------------------------------------
// PBR Material Preview (Sphere) & Folder Drag-and-Drop
// ----------------------------------------------------------------------------

namespace
{

std::string ToLowerAscii( std::string iStr )
{
  std::transform(iStr.begin(), iStr.end(), iStr.begin(), []( unsigned char c ) { return static_cast<char>(std::tolower(c)); });
  return iStr;
}

bool ScanSinglePbrMaterialFolder( const std::filesystem::path & iDir, VulkanRenderLabApp::PbrMaterialFolderEntry & oEntry )
{
  std::error_code ec;
  if ( !std::filesystem::exists(iDir, ec) || !std::filesystem::is_directory(iDir, ec) )
    return false;

  oEntry = VulkanRenderLabApp::PbrMaterialFolderEntry{};
  oEntry._Name       = iDir.filename().string();
  oEntry._FolderPath = iDir.string();

  for ( const auto & de : std::filesystem::directory_iterator(iDir, ec) )
  {
    if ( !de.is_regular_file(ec) )
      continue;
    const std::string ext = ToLowerAscii(de.path().extension().string());
    if ( ( ext != ".png" ) && ( ext != ".jpg" ) && ( ext != ".jpeg" ) && ( ext != ".tga" ) )
      continue;
    const std::string stem = ToLowerAscii(de.path().stem().string());
    if ( ( stem == "albedo" ) || ( stem == "basecolor" ) || ( stem == "base_color" ) || ( stem == "diffuse" ) )
      oEntry._AlbedoPath = de.path().string();
    else if ( ( stem == "normal" ) || ( stem == "normalgl" ) || ( stem == "normal_gl" ) || ( stem == "nrm" ) )
      oEntry._NormalPath = de.path().string();
    else if ( ( stem == "orm" ) || ( stem == "arm" ) || ( stem == "metallicroughness" ) || ( stem == "metalrough" ) )
      oEntry._OrmPath = de.path().string();
  }

  return !oEntry._AlbedoPath.empty();
}

Core::TextureHandle LoadPreviewTextureFromDisk( Assets::Registry & ioAssets, const std::string & iPath )
{
  if ( iPath.empty() )
    return Core::TextureHandle::Invalid();
  if ( const Core::TextureHandle existing = ioAssets.FindTexture(iPath); existing.IsValid() )
    return existing;

  std::vector<uint8_t> rawBytes;
  if ( !Assets::Vfs::Get().ReadBytes(iPath, rawBytes) || rawBytes.empty() )
    return Core::TextureHandle::Invalid();

  int w = 0;
  int h = 0;
  int c = 0;
  unsigned char * pixels = stbi_load_from_memory(rawBytes.data(), static_cast<int>(rawBytes.size()), &w, &h, &c, 4);
  if ( !pixels )
    return Core::TextureHandle::Invalid();

  Assets::Texture tex;
  tex._Name       = std::filesystem::path(iPath).parent_path().filename().string() + "/" + std::filesystem::path(iPath).filename().string();
  tex._SourcePath = iPath;
  tex._Width      = w;
  tex._Height     = h;
  tex._Channels   = 4;
  tex._IsFloat    = false;
  tex._PixelsU8.assign(pixels, pixels + ( static_cast<size_t>(w) * static_cast<size_t>(h) * 4u ));
  stbi_image_free(pixels);

  return ioAssets.AddTexture(std::move(tex), iPath);
}

} // namespace

void VulkanRenderLabApp::DiscoverPbrMaterialFolders( const std::string & iRootDir )
{
  _MatPreviewFolders.clear();
  if ( iRootDir.empty() )
    return;

  std::error_code ec;
  const std::filesystem::path root(iRootDir);
  if ( !std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec) )
    return;

  PbrMaterialFolderEntry single;
  if ( ScanSinglePbrMaterialFolder(root, single) )
  {
    _MatPreviewRootDir = root.string();
    _MatPreviewFolders.push_back(std::move(single));
    _MatPreviewHeroIdx = 0;
    return;
  }

  for ( const auto & de : std::filesystem::directory_iterator(root, ec) )
  {
    if ( !de.is_directory(ec) )
      continue;
    PbrMaterialFolderEntry entry;
    if ( ScanSinglePbrMaterialFolder(de.path(), entry) )
      _MatPreviewFolders.push_back(std::move(entry));
  }

  std::sort(_MatPreviewFolders.begin(), _MatPreviewFolders.end(), []( const auto & iA, const auto & iB ) {
    return ToLowerAscii(iA._Name) < ToLowerAscii(iB._Name);
  });

  if ( !_MatPreviewFolders.empty() )
  {
    _MatPreviewRootDir = root.string();
    _MatPreviewHeroIdx = std::clamp(_MatPreviewHeroIdx, 0, static_cast<int>(_MatPreviewFolders.size()) - 1);
  }
}

bool VulkanRenderLabApp::BuildPbrMaterialPreviewScene( MaterialPreviewLayout iLayout, int iHeroIndex )
{
  if ( _MatPreviewFolders.empty() )
    DiscoverPbrMaterialFolders(_MatPreviewRootDir);
  if ( _MatPreviewFolders.empty() )
  {
    _StatusMessage = "No PBR material folders found in: " + _MatPreviewRootDir;
    return false;
  }

  _MatPreviewLayout  = iLayout;
  _MatPreviewHeroIdx = std::clamp(iHeroIndex, 0, static_cast<int>(_MatPreviewFolders.size()) - 1);

  _PathTracer.ResetAccumulation();
  _OidnTriggeredAtCap = false;
  _PrevViewProjValid  = false;

  if ( _GpuScene.IsInitialized() )
    _GpuScene.ClearScene();

  _World.Clear();
  _Assets.Clear();
  _Extractor.ResetLegacyMapping();
  _EditorWorkspace.SceneEd().SetSelectedEntity(Core::EntityHandle::Invalid());
  _EditorWorkspace.LodEd().OnSceneLoaded();
  _LmbPickArmed = false;

  if ( _SoftRasterizer )
  {
    _SoftRasterizer->Done();
    _SoftRasterizer.reset();
  }
  _SoftScene.reset();
  _SoftExtractor.ResetLegacyMapping();
  _SoftSceneDirty = true;

  _MatPreviewEntities.clear();
  _CurrentSceneIdx = -1;

  // Load HDR environment map for PBR reflections & IBL
  std::string envPath = PathUtils::GetAssetPath("HDR/alps_field_2k.hdr");
  std::error_code ec;
  if ( !std::filesystem::exists(envPath, ec) && !_BgState._EnvMapFiles.empty() )
  {
    const int idx = std::clamp(_BgState._CurrentEnvMapIdx, 0, static_cast<int>(_BgState._EnvMapFiles.size()) - 1);
    envPath = _BgState._EnvMapFiles[static_cast<size_t>(idx)];
  }
  if ( std::filesystem::exists(envPath, ec) )
    LoadEnvMapByPath(envPath);

  const Core::MeshHandle sphereMesh = Assets::GreyboxPrimitives::GetOrCreateSphere(
    _Assets,
    _MatPreviewRadius,
    _MatPreviewSlices,
    _MatPreviewStacks,
    _MatPreviewUvScale);

  for ( PbrMaterialFolderEntry & entry : _MatPreviewFolders )
  {
    const Core::TextureHandle albedoTex = LoadPreviewTextureFromDisk(_Assets, entry._AlbedoPath);
    const Core::TextureHandle normalTex = LoadPreviewTextureFromDisk(_Assets, entry._NormalPath);
    const Core::TextureHandle ormTex    = LoadPreviewTextureFromDisk(_Assets, entry._OrmPath);

    Assets::Material mat;
    mat._Name                 = entry._Name;
    mat._Albedo               = Vec3(1.0f);
    mat._Metallic             = ormTex.IsValid() ? 1.0f : 0.0f;
    mat._Roughness            = ormTex.IsValid() ? 1.0f : 0.5f;
    mat._Reflectance          = 0.5f;
    mat._IOR                  = 1.5f;
    mat._BaseColorTex         = albedoTex;
    mat._NormalMapTex         = normalTex;
    mat._MetallicRoughnessTex = ormTex;
    mat._UseOrmOcclusion      = _MatPreviewUseOrmAo && ormTex.IsValid();
    mat._OcclusionStrength    = _MatPreviewAoStrength;
    entry._MatHandle          = _Assets.AddMaterial(std::move(mat), entry._Name);
  }

  if ( iLayout == MaterialPreviewLayout::HeroSphere )
  {
    const PbrMaterialFolderEntry & hero = _MatPreviewFolders[static_cast<size_t>(_MatPreviewHeroIdx)];
    const Core::EntityHandle ent = _World.CreateEntity(hero._Name);
    World::RenderableComponent rend;
    rend._Mesh           = sphereMesh;
    rend._Material       = hero._MatHandle;
    rend._Visible        = true;
    rend._CastShadow     = true;
    rend._ReceivesDecals = true;
    _World.AddRenderable(ent, rend);
    _MatPreviewEntities.push_back(ent);
    _EditorWorkspace.SceneEd().SetSelectedEntity(ent);

    const Core::EntityHandle key = _World.CreateEntity("PreviewKeyLight");
    _World.GetTransform(key)->_LocalPos = Vec3(3.0f, 4.0f, 4.5f);
    _World.MarkTransformDirty(key);
    World::LightComponent lc;
    lc._Type       = LightType::SphereLight;
    lc._Emission   = Vec3(1.0f, 0.97f, 0.92f);
    lc._Intensity  = 65.0f;
    lc._Radius     = 0.35f;
    lc._CastShadow = true;
    _World.AddLight(key, lc);

    const Core::EntityHandle camEnt = _World.CreateEntity("MainCamera");
    _World.GetTransform(camEnt)->_LocalPos = Vec3(0.0f, 0.0f, 2.8f);
    _World.MarkTransformDirty(camEnt);
    World::CameraComponent cc;
    cc._FovY          = 45.0f;
    cc._Near          = 0.05f;
    cc._Far           = 100.0f;
    cc._OrbitDistance = 2.8f;
    cc._Active        = true;
    _World.AddCamera(camEnt, cc);
  }
  else
  {
    const int count    = static_cast<int>(_MatPreviewFolders.size());
    const int cols     = std::min(count, 3);
    const int rows     = ( count + cols - 1 ) / cols;
    const float spaceX = 2.4f;
    const float spaceY = 2.3f;
    const float startX = -0.5f * spaceX * static_cast<float>(cols - 1);
    const float startY =  0.5f * spaceY * static_cast<float>(rows - 1);

    for ( int i = 0; i < count; ++i )
    {
      const int col = i % cols;
      const int row = i / cols;
      const PbrMaterialFolderEntry & entry = _MatPreviewFolders[static_cast<size_t>(i)];

      const Core::EntityHandle ent = _World.CreateEntity(entry._Name);
      _World.GetTransform(ent)->_LocalPos = Vec3(
        startX + static_cast<float>(col) * spaceX,
        startY - static_cast<float>(row) * spaceY,
        0.0f);
      _World.MarkTransformDirty(ent);

      World::RenderableComponent rend;
      rend._Mesh           = sphereMesh;
      rend._Material       = entry._MatHandle;
      rend._Visible        = true;
      rend._CastShadow     = true;
      rend._ReceivesDecals = true;
      _World.AddRenderable(ent, rend);
      _MatPreviewEntities.push_back(ent);
    }

    const float halfSpanY = 0.5f * spaceY * static_cast<float>(rows - 1) + _MatPreviewRadius;
    const float camDist   = std::max(5.5f, halfSpanY / std::tan(glm::radians(27.0f)) * 1.15f);

    const Core::EntityHandle key = _World.CreateEntity("PreviewKeyLight");
    _World.GetTransform(key)->_LocalPos = Vec3(6.0f, 8.0f, camDist * 0.9f);
    _World.MarkTransformDirty(key);
    World::LightComponent lc;
    lc._Type       = LightType::SphereLight;
    lc._Emission   = Vec3(1.0f, 0.97f, 0.92f);
    lc._Intensity  = 220.0f;
    lc._Radius     = 0.6f;
    lc._CastShadow = true;
    _World.AddLight(key, lc);

    const Core::EntityHandle camEnt = _World.CreateEntity("MainCamera");
    _World.GetTransform(camEnt)->_LocalPos = Vec3(0.0f, 0.0f, camDist);
    _World.MarkTransformDirty(camEnt);
    World::CameraComponent cc;
    cc._FovY          = 54.0f;
    cc._Near          = 0.1f;
    cc._Far           = 200.0f;
    cc._OrbitDistance = camDist;
    cc._Active        = true;
    _World.AddCamera(camEnt, cc);
  }

  _World.UpdateTransformHierarchy();
  SyncLoadedCameraAndLights();
  _World.UpdateTransformHierarchy();
  _World.SnapshotPreviousTransforms();

  Render::FramePacket pkt;
  _Extractor.Extract(_World, _Assets, pkt);
  _GpuScene.SyncFromFramePacket(pkt, _Assets, &_World);
  _Accel.Build(_GpuScene, nullptr, true);

  _Exposure           = 1.5f;
  _ToneMapping        = true;
  _MatPreviewActive   = true;
  _NeedFullAccelBuild = false;
  _NeedTlasUpdate     = false;
  _EditorWorkspace.CaptureBaseline(_World, _Assets);

  if ( iLayout == MaterialPreviewLayout::HeroSphere )
    _StatusMessage = "Material Preview: " + _MatPreviewFolders[static_cast<size_t>(_MatPreviewHeroIdx)]._Name;
  else
    _StatusMessage = "Material Preview Grid: " + std::to_string(_MatPreviewFolders.size()) + " materials";

  return true;
}

bool VulkanRenderLabApp::TryHandleDroppedPbrFolder( const std::string & iDroppedPath )
{
  std::error_code ec;
  const std::filesystem::path p(iDroppedPath);
  if ( !std::filesystem::exists(p, ec) )
    return false;

  if ( std::filesystem::is_directory(p, ec) )
  {
    PbrMaterialFolderEntry single;
    if ( ScanSinglePbrMaterialFolder(p, single) )
    {
      DiscoverPbrMaterialFolders(p.string());
      _ShowMaterialPreviewPanel = true;
      return BuildPbrMaterialPreviewScene(MaterialPreviewLayout::HeroSphere, 0);
    }

    DiscoverPbrMaterialFolders(p.string());
    if ( !_MatPreviewFolders.empty() )
    {
      _ShowMaterialPreviewPanel = true;
      return BuildPbrMaterialPreviewScene(MaterialPreviewLayout::GalleryGrid, 0);
    }
    return false;
  }

  const std::string ext = ToLowerAscii(p.extension().string());
  if ( ( ext == ".png" ) || ( ext == ".jpg" ) || ( ext == ".jpeg" ) || ( ext == ".tga" ) )
  {
    PbrMaterialFolderEntry single;
    if ( ScanSinglePbrMaterialFolder(p.parent_path(), single) )
    {
      DiscoverPbrMaterialFolders(p.parent_path().string());
      _ShowMaterialPreviewPanel = true;
      return BuildPbrMaterialPreviewScene(MaterialPreviewLayout::HeroSphere, 0);
    }
  }

  return false;
}

void VulkanRenderLabApp::RefreshMaterialPreviewSphereMesh()
{
  if ( !_MatPreviewActive || _MatPreviewEntities.empty() )
    return;

  const Core::MeshHandle sphereMesh = Assets::GreyboxPrimitives::GetOrCreateSphere(
    _Assets,
    _MatPreviewRadius,
    _MatPreviewSlices,
    _MatPreviewStacks,
    _MatPreviewUvScale);

  for ( Core::EntityHandle e : _MatPreviewEntities )
  {
    if ( World::RenderableComponent * rend = _World.GetRenderable(e) )
    {
      rend->_Mesh = sphereMesh;
      _World.MarkRenderableDirty(e);
    }
  }

  _NeedFullAccelBuild = true;
  _SoftSceneDirty     = true;
  _PathTracer.ResetAccumulation();
  _OidnTriggeredAtCap = false;
}

void VulkanRenderLabApp::ApplyMaterialPreviewOrmSettings()
{
  if ( !_MatPreviewActive )
    return;

  bool anyChanged = false;
  for ( const PbrMaterialFolderEntry & entry : _MatPreviewFolders )
  {
    Assets::Material * mat = _Assets.GetMaterial(entry._MatHandle);
    if ( !mat )
      continue;
    mat->_UseOrmOcclusion   = _MatPreviewUseOrmAo && mat->_MetallicRoughnessTex.IsValid();
    mat->_OcclusionStrength = _MatPreviewAoStrength;
    _Assets.MarkMaterialDirty(entry._MatHandle);
    anyChanged = true;
  }

  if ( anyChanged )
  {
    _SoftSceneDirty     = true;
    _PathTracer.ResetAccumulation();
    _OidnTriggeredAtCap = false;
  }
}

void VulkanRenderLabApp::DrawMaterialPreviewPanel()
{
  if ( !_ShowMaterialPreviewPanel )
    return;

  ImGui::SetNextWindowPos(ImVec2(394.0f, 32.0f), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(350.0f, 410.0f), ImGuiCond_FirstUseEver);

  if ( !ImGui::Begin("Material Preview (Sphere)", &_ShowMaterialPreviewPanel) )
  {
    ImGui::End();
    return;
  }

  ImGui::TextDisabled("Tip: Drag & drop any PBR_* folder or parent");
  ImGui::TextDisabled("directory onto RenderLab to preview it.");
  ImGui::Separator();

  ImGui::TextWrapped("Root: %s", _MatPreviewRootDir.c_str());
  if ( ImGui::Button("Rescan Root") )
  {
    DiscoverPbrMaterialFolders(_MatPreviewRootDir);
    if ( _MatPreviewActive && !_MatPreviewFolders.empty() )
      BuildPbrMaterialPreviewScene(_MatPreviewLayout, _MatPreviewHeroIdx);
  }
  ImGui::SameLine();
  if ( ImGui::Button("Load HumorlessHal") )
  {
    _MatPreviewRootDir = PathUtils::GetRepoPath("HumorlessHal/Assets/Environments/Materials");
    DiscoverPbrMaterialFolders(_MatPreviewRootDir);
    BuildPbrMaterialPreviewScene(_MatPreviewLayout, 0);
  }

  ImGui::Separator();
  ImGui::Text("Discovered PBR Folders: %u", static_cast<unsigned int>(_MatPreviewFolders.size()));

  int layoutMode = static_cast<int>(_MatPreviewLayout);
  if ( ImGui::RadioButton("Single Hero Sphere", layoutMode == 0) )
  {
    _MatPreviewLayout = MaterialPreviewLayout::HeroSphere;
    if ( !_MatPreviewFolders.empty() )
      BuildPbrMaterialPreviewScene(_MatPreviewLayout, _MatPreviewHeroIdx);
  }
  ImGui::SameLine();
  if ( ImGui::RadioButton("Gallery Grid", layoutMode == 1) )
  {
    _MatPreviewLayout = MaterialPreviewLayout::GalleryGrid;
    if ( !_MatPreviewFolders.empty() )
      BuildPbrMaterialPreviewScene(_MatPreviewLayout, _MatPreviewHeroIdx);
  }

  if ( !_MatPreviewFolders.empty() )
  {
    const int count = static_cast<int>(_MatPreviewFolders.size());
    _MatPreviewHeroIdx = std::clamp(_MatPreviewHeroIdx, 0, count - 1);

    auto switchHeroMaterial = [&]( int iNewIdx )
    {
      _MatPreviewHeroIdx = ( ( iNewIdx % count ) + count ) % count;
      if ( _MatPreviewActive && ( _MatPreviewLayout == MaterialPreviewLayout::HeroSphere ) && !_MatPreviewEntities.empty() )
      {
        const Core::EntityHandle heroEnt = _MatPreviewEntities.front();
        const PbrMaterialFolderEntry & entry = _MatPreviewFolders[static_cast<size_t>(_MatPreviewHeroIdx)];
        if ( World::RenderableComponent * rend = _World.GetRenderable(heroEnt) )
        {
          rend->_Material = entry._MatHandle;
          _World.MarkRenderableDirty(heroEnt);
          _PathTracer.ResetAccumulation();
          _OidnTriggeredAtCap = false;
          _SoftSceneDirty     = true;
          _StatusMessage      = "Material Preview: " + entry._Name;
        }
      }
      else
      {
        BuildPbrMaterialPreviewScene(MaterialPreviewLayout::HeroSphere, _MatPreviewHeroIdx);
      }
    };

    if ( ImGui::Button("< Prev") )
      switchHeroMaterial(_MatPreviewHeroIdx - 1);
    ImGui::SameLine();
    if ( ImGui::Button("Next >") )
      switchHeroMaterial(_MatPreviewHeroIdx + 1);
    ImGui::SameLine();

    const char * previewName = _MatPreviewFolders[static_cast<size_t>(_MatPreviewHeroIdx)]._Name.c_str();
    if ( ImGui::BeginCombo("Material", previewName) )
    {
      for ( int i = 0; i < count; ++i )
      {
        const bool sel = ( i == _MatPreviewHeroIdx );
        if ( ImGui::Selectable(_MatPreviewFolders[static_cast<size_t>(i)]._Name.c_str(), sel) )
          switchHeroMaterial(i);
        if ( sel )
          ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
  }

  ImGui::Separator();
  ImGui::Text("Sphere UVs & Tessellation");

  bool meshChanged = false;
  if ( ImGui::Button("1x1") ) { _MatPreviewUvScale = Vec2(1.0f, 1.0f); meshChanged = true; }
  ImGui::SameLine();
  if ( ImGui::Button("2x1") ) { _MatPreviewUvScale = Vec2(2.0f, 1.0f); meshChanged = true; }
  ImGui::SameLine();
  if ( ImGui::Button("4x2") ) { _MatPreviewUvScale = Vec2(4.0f, 2.0f); meshChanged = true; }
  ImGui::SameLine();
  if ( ImGui::Button("6x3") ) { _MatPreviewUvScale = Vec2(6.0f, 3.0f); meshChanged = true; }

  meshChanged |= ImGui::SliderFloat2("UV Tiling (U, V)", &_MatPreviewUvScale.x, 0.25f, 8.0f, "%.2f");
  int slices = static_cast<int>(_MatPreviewSlices);
  int stacks = static_cast<int>(_MatPreviewStacks);
  if ( ImGui::SliderInt("Slices", &slices, 16, 128) )
  {
    _MatPreviewSlices = static_cast<uint32_t>(slices);
    meshChanged = true;
  }
  if ( ImGui::SliderInt("Stacks", &stacks, 8, 64) )
  {
    _MatPreviewStacks = static_cast<uint32_t>(stacks);
    meshChanged = true;
  }
  if ( meshChanged )
    RefreshMaterialPreviewSphereMesh();

  ImGui::Separator();
  ImGui::Text("ORM Ambient Occlusion (R Channel)");
  bool ormChanged = ImGui::Checkbox("Enable ORM Occlusion", &_MatPreviewUseOrmAo);
  if ( _MatPreviewUseOrmAo )
    ormChanged |= ImGui::SliderFloat("AO Strength", &_MatPreviewAoStrength, 0.0f, 1.0f, "%.3f");
  if ( ormChanged )
    ApplyMaterialPreviewOrmSettings();

  ImGui::End();
}

void VulkanRenderLabApp::SyncLoadedCameraAndLights()
{
  // Compute world bounds of all loaded meshes for fallback framing & move speed scaling
  Vec3 bMin( std::numeric_limits<float>::max());
  Vec3 bMax(-std::numeric_limits<float>::max());
  bool hasBounds = false;

  const auto & renderHandles = _World.Renderables().Handles();
  for ( Core::EntityHandle e : renderHandles )
  {
    const World::RenderableComponent * r = _World.GetRenderable(e);
    const World::TransformComponent  * t = _World.GetTransform(e);
    if ( !r || !t )
      continue;
    const Assets::Mesh * mesh = _Assets.GetMesh(r->_Mesh);
    if ( !mesh || mesh->_Vertices.empty() )
      continue;

    const Mat4x4 m = t->_WorldMatrix;
    const World::SkinInstanceComponent * skin = _World.GetSkinInstance(e);
    if ( skin && !skin->_PosedVertices.empty() )
    {
      Vec3 pMin( std::numeric_limits<float>::max());
      Vec3 pMax(-std::numeric_limits<float>::max());
      for ( const Vec3 & pv : skin->_PosedVertices )
      {
        pMin = glm::min(pMin, pv);
        pMax = glm::max(pMax, pv);
      }
      AABB<Vec3> posedBox;
      posedBox._Low  = pMin;
      posedBox._High = pMax;
      Vec3 corners[8];
      posedBox.Corners(corners);
      for ( int c = 0; c < 8; ++c )
      {
        const Vec3 wp = Vec3(m * Vec4(corners[c], 1.0f));
        bMin = glm::min(bMin, wp);
        bMax = glm::max(bMax, wp);
        hasBounds = true;
      }
    }
    else
    {
      Vec3 corners[8];
      mesh->_LocalBounds.Corners(corners);
      for ( int c = 0; c < 8; ++c )
      {
        const Vec3 wp = Vec3(m * Vec4(corners[c], 1.0f));
        bMin = glm::min(bMin, wp);
        bMax = glm::max(bMax, wp);
        hasBounds = true;
      }
    }
  }

  const Vec3 sceneCenter = hasBounds ? (0.5f * (bMin + bMax)) : Vec3(0.0f);
  const float sceneRadius = hasBounds ? std::max(0.5f, glm::length(bMax - bMin) * 0.5f) : 3.0f;
  _CamState._MoveSpeed = std::max(0.5f, sceneRadius * 0.75f);

  const Core::EntityHandle camEnt = _World.GetActiveCameraEntity();
  if ( camEnt.IsValid() )
  {
    const World::CameraComponent    * camComp = _World.GetCamera(camEnt);
    const World::TransformComponent * camTr   = _World.GetTransform(camEnt);
    if ( camComp && camTr )
    {
      const Vec3 pos = camTr->_LocalPos;
      const glm::quat q(camTr->_LocalRot.w, camTr->_LocalRot.x, camTr->_LocalRot.y, camTr->_LocalRot.z);
      const Vec3 forward = glm::normalize(q * Vec3(0.0f, 0.0f, -1.0f));
      const float dist   = ( camComp->_OrbitDistance > 0.0f )
        ? camComp->_OrbitDistance
        : std::max(0.5f, glm::length(sceneCenter - pos));
      const float fovDeg = ( camComp->_FovY > 1.0f ) ? camComp->_FovY : 60.0f;

      _Camera.SetCameraMode(CameraMode::Orbit);
      _Camera.Initialize(pos, pos + forward * dist, fovDeg);
      _Camera.SetProjection(camComp->_Orthographic ? CameraProjection::Orthographic : CameraProjection::Perspective);
      _Camera.SetOrthographicHeight(camComp->_OrthoHeight);
      _Camera.SetZNearFar(std::max(0.01f, camComp->_Near), std::max(10.0f, camComp->_Far));

      _CamState._DefaultPos    = pos;
      _CamState._DefaultTarget = pos + forward * dist;
      _CamState._DefaultFovDeg = fovDeg;
    }
  }
  else
  {
    const Vec3 eye = sceneCenter + Vec3(0.0f, sceneRadius * 0.4f, sceneRadius * 2.2f);
    _Camera.SetCameraMode(CameraMode::Orbit);
    _Camera.Initialize(eye, sceneCenter, 60.0f);
    _Camera.SetProjection(CameraProjection::Perspective);
    _Camera.SetZNearFar(std::max(0.01f, sceneRadius * 0.01f), std::max(100.0f, sceneRadius * 20.0f));

    _CamState._DefaultPos    = eye;
    _CamState._DefaultTarget = sceneCenter;
    _CamState._DefaultFovDeg = 60.0f;
  }

  // Seed a default key light if an unlit .obj / .gltf was opened directly (and no HDR envmap is present)
  const bool hasEnvMap = !_Assets.EnvMapHandles().empty();
  if ( _World.Lights().Empty() && !hasEnvMap )
  {
    const Core::EntityHandle key = _World.CreateEntity("DefaultKeyLight");
    _World.GetTransform(key)->_LocalPos = sceneCenter + Vec3(sceneRadius, sceneRadius * 1.8f, sceneRadius * 1.5f);
    _World.MarkTransformDirty(key);

    World::LightComponent lc;
    lc._Type      = LightType::SphereLight;
    lc._Emission  = Vec3(1.0f, 0.96f, 0.90f);
    lc._Intensity = sceneRadius * sceneRadius * 6.0f;
    lc._Radius    = std::max(0.1f, sceneRadius * 0.1f);
    _World.AddLight(key, lc);
  }
}

void VulkanRenderLabApp::OpenSceneDialog()
{
  std::filesystem::path selected;
  std::string err;
  const NativeFileDialogResult res = OpenFileDialog(
    "scene,json,gltf,glb,obj",
    std::filesystem::path(PathUtils::GetAssetPath("")),
    selected,
    err);
  if ( res == NativeFileDialogResult::Selected )
    LoadSceneByPath(selected.string());
}

// ----------------------------------------------------------------------------
// SoftwareRasterizer Bridge (CPU + Vulkan SoftwareBlitPass)
// ----------------------------------------------------------------------------

void VulkanRenderLabApp::EnsureSoftwareRasterizerSynced( uint32_t iRenderW, uint32_t iRenderH )
{
  auto syncLightsToSoftScene = [&]() {
    if ( !_SoftScene )
      return;
    while ( _SoftScene->GetNbLights() > 0 )
      _SoftScene->RemoveLight(0u);

    const auto & lightHandles = _World.Lights().Handles();
    const auto & lightData    = _World.Lights().Data();
    for ( size_t i = 0u; i < lightHandles.size(); ++i )
    {
      const World::LightComponent & lc = lightData[i];
      RTRT::Light l;
      if ( const World::TransformComponent * tr = _World.GetTransform(lightHandles[i]) )
        l._Pos = Vec3(tr->_WorldMatrix[3]);
      l._Emission     = lc._Emission;
      l._DirU         = lc._DirU;
      l._DirV         = lc._DirV;
      l._CastShadow   = lc._CastShadow;
      l._Intensity    = lc._Intensity;
      l._Radius       = lc._Radius;
      l._ShadowRadius = lc._ShadowRadius;
      l._Area         = lc._Area;
      l._Type         = static_cast<float>(lc._Type);
      _SoftScene->AddLight(l);
    }

    if ( _SoftRasterizer )
      _SoftRasterizer->Notify(DirtyState::SceneLights);
  };

  if ( !_SoftScene )
  {
    if ( !_World.SkinInstances().Empty() )
      _World.UpdateSkinning(_Assets, true);

    _SoftScene = std::make_unique<Scene>();
    _SoftSettings = _LegacyLoadSettings;
    _SoftSettings._WindowResolution = Vec2i(static_cast<int>(iRenderW), static_cast<int>(iRenderH));
    _SoftSettings._RenderResolution = Vec2i(static_cast<int>(iRenderW), static_cast<int>(iRenderH));
    _SoftSettings._RenderScale      = 100;
    _SoftSettings._FXAA             = false;
    _SoftSettings._TiledRendering   = true;
    _SoftSettings._TileResolution   = Vec2i(64, 64);
    _SoftSettings._NbThreads        = _SoftNbThreads;

    // Build _SoftScene exclusively via _SoftExtractor from _World + _Assets so
    // _EntityToLegacyInstId tracks every MeshInstance (avoiding duplicates on edit).
    Render::FramePacket fullPkt;
    fullPkt._DirtyTextures  = _Assets.TextureHandles();
    fullPkt._DirtyMaterials = _Assets.MaterialHandles();
    fullPkt._DirtyMeshes    = _Assets.MeshHandles();

    const auto & renderHandles = _World.Renderables().Handles();
    fullPkt._UpdatedInstances.reserve(renderHandles.size());
    for ( Core::EntityHandle entity : renderHandles )
    {
      const World::RenderableComponent * rend = _World.GetRenderable(entity);
      const World::TransformComponent  * tr   = _World.GetTransform(entity);
      if ( !rend || !tr )
        continue;

      Render::InstanceDelta delta;
      delta._Entity          = entity;
      delta._Mesh            = rend->_Mesh;
      delta._Material        = rend->_Material;
      delta._WorldMatrix     = tr->_WorldMatrix;
      delta._PrevWorldMatrix = tr->_PrevWorldMatrix;
      delta._Visible         = rend->_Visible;
      delta._CastShadow      = rend->_CastShadow;
      delta._RayTraceMask    = rend->_RayTraceMask;
      delta._LayerMask       = rend->_LayerMask;
      delta._HasSkinnedPose  = ( _World.GetSkinInstance(entity) != nullptr );
      fullPkt._UpdatedInstances.push_back(delta);
    }

    _SoftExtractor.ResetLegacyMapping();
    _SoftExtractor.SyncToLegacyScene(fullPkt, _World, _Assets, *_SoftScene, nullptr);
    syncLightsToSoftScene();

    if ( !_Assets.EnvMapHandles().empty() )
    {
      if ( const Assets::EnvMap * env = _Assets.GetEnvMap(_Assets.EnvMapHandles().back()) )
      {
        const std::string envPath = !env->_SourcePath.empty() ? env->_SourcePath : env->_Name;
        if ( !envPath.empty() )
          _SoftScene->LoadEnvMap(envPath);
      }
    }

    _SoftRasterizer = std::make_unique<SoftwareRasterizer>(*_SoftScene, _SoftSettings);
    _SoftRasterizer->SetPresenter(std::make_unique<Render::NullSoftwarePresenter>());
    _SoftRasterizer->Initialize();
    _SoftSceneDirty = false;
  }

  if ( !_SoftScene || !_SoftRasterizer )
    return;

  if ( ( _SoftSettings._RenderResolution.x != static_cast<int>(iRenderW) ) ||
       ( _SoftSettings._RenderResolution.y != static_cast<int>(iRenderH) ) )
  {
    _SoftSettings._WindowResolution = Vec2i(static_cast<int>(iRenderW), static_cast<int>(iRenderH));
    _SoftSettings._RenderResolution = Vec2i(static_cast<int>(iRenderW), static_cast<int>(iRenderH));
    _SoftRasterizer->Notify(DirtyState::RenderSettings);
  }

  _SoftSettings._Exposure         = _Exposure;
  _SoftSettings._ToneMapping      = _ToneMapping;
  _SoftSettings._ShowLights       = _ShowLights;
  _SoftSettings._BackgroundColor  = _BgState._BackgroundColor;
  _SoftSettings._SkyAtmosphere    = _BgState._SkyAtmosphere;
  _SoftSettings._EnableSkybox     = _BgState._SkyAtmosphere.IsAtmosphereActive() || ( _BgState._EnableSkybox && _SoftScene->GetEnvMap().IsInitialized() );
  _SoftSettings._EnableBackGround = _SoftSettings._EnableSkybox;
  _SoftSettings._SkyBoxRotation   = _BgState._SkyRotationDeg;

  _SoftScene->GetCamera() = _Camera;
  _SoftRasterizer->Notify(DirtyState::SceneCamera);

  if ( _SoftSceneDirty )
  {
    syncLightsToSoftScene();
    _SoftRasterizer->Notify(DirtyState::RenderSettings);
    _SoftSceneDirty = false;
  }
}

// ----------------------------------------------------------------------------
// Screenshot Readback & PNG Export
// ----------------------------------------------------------------------------

bool VulkanRenderLabApp::SaveRgba8Screenshot(
  const uint8_t * iPixels,
  uint32_t        iWidth,
  uint32_t        iHeight,
  bool            iSwapRB,
  bool            iFlipY )
{
  if ( !iPixels || ( iWidth == 0u ) || ( iHeight == 0u ) )
    return false;

  const std::filesystem::path outDir = PathUtils::GetScreenshotPath("");
  std::error_code ec;
  std::filesystem::create_directories(outDir, ec);

  const auto now = std::chrono::system_clock::now();
  const std::time_t tt = std::chrono::system_clock::to_time_t(now);
  std::tm tmBuf = {};
#if defined(_WIN32)
  localtime_s(&tmBuf, &tt);
#else
  localtime_r(&tt, &tmBuf);
#endif

  std::ostringstream oss;
  oss << "RenderLab_" << std::put_time(&tmBuf, "%Y%m%d_%H%M%S") << "_" << _PresentedFrames << ".png";
  const std::filesystem::path outPath = outDir / oss.str();

  std::vector<uint8_t> rgba(static_cast<size_t>(iWidth) * static_cast<size_t>(iHeight) * 4u);
  const size_t rowBytes = static_cast<size_t>(iWidth) * 4u;
  for ( uint32_t y = 0u; y < iHeight; ++y )
  {
    const uint32_t srcY = iFlipY ? ( iHeight - 1u - y ) : y;
    const uint8_t * srcRow = iPixels + static_cast<size_t>(srcY) * rowBytes;
    uint8_t * dstRow       = rgba.data() + static_cast<size_t>(y) * rowBytes;
    for ( uint32_t x = 0u; x < iWidth; ++x )
    {
      const size_t o = static_cast<size_t>(x) * 4u;
      if ( iSwapRB )
      {
        dstRow[o + 0u] = srcRow[o + 2u];
        dstRow[o + 1u] = srcRow[o + 1u];
        dstRow[o + 2u] = srcRow[o + 0u];
        dstRow[o + 3u] = 255u;
      }
      else
      {
        dstRow[o + 0u] = srcRow[o + 0u];
        dstRow[o + 1u] = srcRow[o + 1u];
        dstRow[o + 2u] = srcRow[o + 2u];
        dstRow[o + 3u] = 255u;
      }
    }
  }

  const int ok = stbi_write_png(
    outPath.string().c_str(),
    static_cast<int>(iWidth),
    static_cast<int>(iHeight),
    4,
    rgba.data(),
    static_cast<int>(rowBytes));

  if ( ok != 0 )
  {
    _StatusMessage = "Saved screenshot: " + outPath.filename().string();
    return true;
  }
  _StatusMessage = "Failed to save screenshot: " + outPath.string();
  return false;
}

void VulkanRenderLabApp::FinalizePendingScreenshot( Framework::AppContext & ioContext )
{
  if ( !_PendingShotBuf.IsValid() || !ioContext._GpuDevice )
    return;

  ioContext._GpuDevice->WaitIdle();

  const size_t bytes = static_cast<size_t>(_PendingShotWidth) * static_cast<size_t>(_PendingShotHeight) * 4u;
  std::vector<uint8_t> raw(bytes);
  if ( ioContext._GpuDevice->ReadbackBuffer(_PendingShotBuf, raw.data(), bytes) )
  {
    const bool swapRB = ( _PendingShotFormat == Gpu::Format::BGRA8Unorm ) || ( _PendingShotFormat == Gpu::Format::BGRA8Srgb );
    SaveRgba8Screenshot(raw.data(), _PendingShotWidth, _PendingShotHeight, swapRB, false);
  }

  ioContext._GpuDevice->DestroyBuffer(_PendingShotBuf);
  _PendingShotBuf = Gpu::BufferHandle::Invalid();
  if ( _PendingShotTex.IsValid() )
  {
    ioContext._GpuDevice->DestroyTexture(_PendingShotTex);
    _PendingShotTex = Gpu::TextureHandle::Invalid();
  }
}

// ----------------------------------------------------------------------------
// Per-Frame Update & Input
// ----------------------------------------------------------------------------

void VulkanRenderLabApp::ProcessCameraInput( Framework::AppContext & ioContext, float iDeltaTime )
{
  if ( !ioContext._Window )
    return;

  ImGuiIO & io = ImGui::GetIO();
  GLFWwindow * win = ioContext._Window.get();
  bool camMoved = false;

  const bool rmbDown = !io.WantCaptureMouse && !ImGuizmo::IsUsing() && ImGui::IsMouseDown(ImGuiMouseButton_Right);
  const bool mmbDown = !io.WantCaptureMouse && !ImGuizmo::IsUsing() && ImGui::IsMouseDown(ImGuiMouseButton_Middle);
  const bool lmbDown = !io.WantCaptureMouse && !ImGuizmo::IsUsing() && !ImGuizmo::IsOver() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
  const bool altDown = ( glfwGetKey(win, GLFW_KEY_LEFT_ALT) == GLFW_PRESS ) ||
                       ( glfwGetKey(win, GLFW_KEY_RIGHT_ALT) == GLFW_PRESS );

  if ( !mmbDown )
  {
    _MiddleLeftWasDown = false;
    _MiddleZoomLatch   = false;
  }

  _Camera.SetCameraMode(rmbDown ? CameraMode::FreeLook : CameraMode::Orbit);

  if ( !io.WantCaptureMouse && !ImGuizmo::IsUsing() )
  {
    const float dx = io.MouseDelta.x;
    const float dy = io.MouseDelta.y;
    const bool hasDelta = ( std::abs(dx) > 0.0f ) || ( std::abs(dy) > 0.0f );

    if ( rmbDown )
    {
      if ( hasDelta )
      {
        _Camera.OffsetOrientations(1.0f * dx, -0.5f * dy);
        camMoved = true;
      }
    }
    else if ( mmbDown )
    {
      if ( lmbDown )
      {
        _MiddleLeftWasDown = true;
        if ( hasDelta )
        {
          _Camera.OffsetOrientations(1.0f * dx, -0.5f * dy);
          camMoved = true;
        }
      }
      else if ( _MiddleLeftWasDown || _MiddleZoomLatch )
      {
        _MiddleZoomLatch = true;
        if ( std::abs(dy) > 0.0f )
        {
          const float zoomScale = 0.01f * std::max(0.25f, _Camera.GetRadius() * 0.2f);
          const float newRadius = _Camera.GetRadius() + zoomScale * dy;
          if ( newRadius > 0.02f )
          {
            _Camera.SetRadius(newRadius);
            camMoved = true;
          }
        }
      }
      else if ( hasDelta )
      {
        const float panScale = 0.01f * std::max(0.2f, _Camera.GetRadius() * 0.2f);
        _Camera.Strafe(panScale * dx, panScale * dy);
        camMoved = true;
      }
    }
    else if ( altDown && lmbDown && hasDelta )
    {
      _Camera.OffsetOrientations(1.0f * dx, -0.5f * dy);
      camMoved = true;
    }

    if ( std::abs(io.MouseWheel) > 1e-4f )
    {
      const float wheel = _CamState._InvertScrollZoom ? -io.MouseWheel : io.MouseWheel;
      if ( _Camera.IsOrthographic() )
      {
        _Camera.SetOrthographicHeight(std::max(0.05f, _Camera.GetOrthographicHeight() * (1.0f - wheel * 0.12f)));
      }
      else
      {
        const float newRadius = std::max(0.05f, _Camera.GetRadius() * (1.0f - wheel * 0.12f));
        _Camera.SetRadius(newRadius);
      }
      camMoved = true;
    }
  }

  if ( !io.WantCaptureKeyboard )
  {
    if ( glfwGetKey(win, GLFW_KEY_ESCAPE) == GLFW_PRESS )
      ioContext._ShouldQuit = true;

    const float boost = ( glfwGetKey(win, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ) ? 3.0f : 1.0f;
    const float step  = _CamState._MoveSpeed * boost * iDeltaTime;

    if ( rmbDown )
    {
      if ( glfwGetKey(win, GLFW_KEY_W) == GLFW_PRESS ) { _Camera.Walk( step);       camMoved = true; }
      if ( glfwGetKey(win, GLFW_KEY_S) == GLFW_PRESS ) { _Camera.Walk(-step);       camMoved = true; }
      if ( glfwGetKey(win, GLFW_KEY_A) == GLFW_PRESS ) { _Camera.Strafe( step, 0);  camMoved = true; }
      if ( glfwGetKey(win, GLFW_KEY_D) == GLFW_PRESS ) { _Camera.Strafe(-step, 0);  camMoved = true; }
      if ( glfwGetKey(win, GLFW_KEY_E) == GLFW_PRESS ) { _Camera.Strafe(0,  step);  camMoved = true; }
      if ( glfwGetKey(win, GLFW_KEY_Q) == GLFW_PRESS ) { _Camera.Strafe(0, -step);  camMoved = true; }
    }
    else
    {
      if ( glfwGetKey(win, GLFW_KEY_W) == GLFW_PRESS )
      {
        if ( _Camera.IsOrthographic() )
          _Camera.SetOrthographicHeight(std::max(0.05f, _Camera.GetOrthographicHeight() - step));
        else
          _Camera.SetRadius(std::max(0.05f, _Camera.GetRadius() - step));
        camMoved = true;
      }
      if ( glfwGetKey(win, GLFW_KEY_S) == GLFW_PRESS )
      {
        if ( _Camera.IsOrthographic() )
          _Camera.SetOrthographicHeight(_Camera.GetOrthographicHeight() + step);
        else
          _Camera.SetRadius(_Camera.GetRadius() + step);
        camMoved = true;
      }
      if ( glfwGetKey(win, GLFW_KEY_A) == GLFW_PRESS )
      {
        _Camera.OffsetOrientations(100.0f * iDeltaTime, 0.0f);
        camMoved = true;
      }
      if ( glfwGetKey(win, GLFW_KEY_D) == GLFW_PRESS )
      {
        _Camera.OffsetOrientations(-100.0f * iDeltaTime, 0.0f);
        camMoved = true;
      }
    }
  }

  if ( camMoved )
  {
    _PathTracer.ResetAccumulation();
    _OidnTriggeredAtCap = false;
  }
}

// ----------------------------------------------------------------------------
// Viewport Picking (Ray-Mesh & Ray-Light Selection)
// ----------------------------------------------------------------------------

bool VulkanRenderLabApp::BuildPickingRay(
  const Vec2 & iScreenPos,
  const Vec2 & iViewportPos,
  const Vec2 & iViewportSize,
  Vec3 &       oRayOrigin,
  Vec3 &       oRayDir ) const
{
  if ( ( iViewportSize.x <= 1.0f ) || ( iViewportSize.y <= 1.0f ) )
    return false;

  const float u = ( iScreenPos.x - iViewportPos.x ) / iViewportSize.x;
  const float v = ( iScreenPos.y - iViewportPos.y ) / iViewportSize.y;
  if ( ( u < 0.0f ) || ( u > 1.0f ) || ( v < 0.0f ) || ( v > 1.0f ) )
    return false;

  const float ndcX = 2.0f * u - 1.0f;
  const float ndcY = 1.0f - 2.0f * v;

  Mat4x4 view(1.0f);
  Mat4x4 proj(1.0f);
  Camera & cam = const_cast<Camera &>(_Camera);
  cam.ComputeLookAtMatrix(view);
  cam.ComputeProjMatrix(iViewportSize.x / iViewportSize.y, proj);

  const Mat4x4 invViewProj = glm::inverse(proj * view);
  Vec4 nearPt = invViewProj * Vec4(ndcX, ndcY, -1.0f, 1.0f);
  Vec4 farPt  = invViewProj * Vec4(ndcX, ndcY,  1.0f, 1.0f);
  if ( std::abs(nearPt.w) > 1e-8f )
    nearPt /= nearPt.w;
  if ( std::abs(farPt.w) > 1e-8f )
    farPt /= farPt.w;

  oRayOrigin = cam.IsOrthographic() ? Vec3(nearPt) : cam.GetPos();
  const Vec3 dirVec = cam.IsOrthographic() ? cam.GetForward() : ( Vec3(farPt) - oRayOrigin );
  const float dirLen = glm::length(dirVec);
  if ( dirLen <= 1e-8f )
    return false;

  oRayDir = dirVec / dirLen;
  return true;
}

Core::EntityHandle VulkanRenderLabApp::PickEntityAtScreenPos(
  const Vec2 & iScreenPos,
  const Vec2 & iViewportPos,
  const Vec2 & iViewportSize ) const
{
  Vec3 rayOrigin(0.0f);
  Vec3 rayDir(0.0f);
  if ( !BuildPickingRay(iScreenPos, iViewportPos, iViewportSize, rayOrigin, rayDir) )
    return Core::EntityHandle::Invalid();

  Core::EntityHandle bestEntity = Core::EntityHandle::Invalid();
  float nearestDist = std::numeric_limits<float>::max();

  // 1. Intersect visible renderable meshes (handles both static and skinned meshes)
  const auto & renderHandles = _World.Renderables().Handles();
  for ( Core::EntityHandle entity : renderHandles )
  {
    const World::RenderableComponent * rend = _World.GetRenderable(entity);
    const World::TransformComponent  * tr   = _World.GetTransform(entity);
    if ( !rend || !tr || !rend->_Visible )
      continue;

    const Assets::Mesh * mesh = _Assets.GetMesh(rend->_Mesh);
    if ( !mesh || mesh->_Indices.empty() )
      continue;

    const World::SkinInstanceComponent * skin = _World.GetSkinInstance(entity);
    const bool useSkinned = ( skin && !skin->_PosedVertices.empty() );
    const std::vector<Vec3> & vertices = useSkinned ? skin->_PosedVertices : mesh->_Vertices;
    if ( vertices.empty() )
      continue;

    if ( std::abs(glm::determinant(tr->_WorldMatrix)) < 1e-12f )
      continue;

    const Mat4x4 invWorld = glm::inverse(tr->_WorldMatrix);
    const Vec3 localOrigin = Vec3(invWorld * Vec4(rayOrigin, 1.0f));
    const Vec3 localDirRaw = Vec3(invWorld * Vec4(rayDir, 0.0f));
    const float localDirLen = glm::length(localDirRaw);
    if ( localDirLen <= 1e-8f )
      continue;
    const Vec3 localDir = localDirRaw / localDirLen;

    if ( !useSkinned )
    {
      float boxHitT = 0.0f;
      if ( !MathUtil::IntersectRayAABB(localOrigin, localDir, mesh->_LocalBounds, boxHitT) )
        continue;
    }

    const size_t vertCount = vertices.size();
    const auto & indices   = mesh->_Indices;
    for ( size_t i = 0u; i + 2u < indices.size(); i += 3u )
    {
      const int idx0 = indices[i + 0u].x;
      const int idx1 = indices[i + 1u].x;
      const int idx2 = indices[i + 2u].x;
      if ( ( idx0 < 0 ) || ( idx1 < 0 ) || ( idx2 < 0 ) ||
           ( static_cast<size_t>(idx0) >= vertCount ) ||
           ( static_cast<size_t>(idx1) >= vertCount ) ||
           ( static_cast<size_t>(idx2) >= vertCount ) )
      {
        continue;
      }

      float triHitT = 0.0f;
      if ( MathUtil::IntersectRayTriangle(
             localOrigin, localDir,
             vertices[static_cast<size_t>(idx0)],
             vertices[static_cast<size_t>(idx1)],
             vertices[static_cast<size_t>(idx2)],
             triHitT) )
      {
        const Vec3 localHit = localOrigin + localDir * triHitT;
        const Vec3 worldHit = Vec3(tr->_WorldMatrix * Vec4(localHit, 1.0f));
        const float worldDist = glm::length(worldHit - rayOrigin);
        if ( worldDist < nearestDist )
        {
          nearestDist = worldDist;
          bestEntity  = entity;
        }
      }
    }
  }

  // 2. Intersect non-distant lights (sphere proxy around light position)
  const auto & lightHandles = _World.Lights().Handles();
  for ( Core::EntityHandle entity : lightHandles )
  {
    const World::LightComponent     * light = _World.GetLight(entity);
    const World::TransformComponent * tr    = _World.GetTransform(entity);
    if ( !light || !tr || ( light->_Type == LightType::DistantLight ) )
      continue;

    const Vec3 center = Vec3(tr->_WorldMatrix[3]);
    const float radius = std::max(light->_Radius, 0.2f);
    const Vec3 oc = rayOrigin - center;
    const float b = glm::dot(oc, rayDir);
    const float c = glm::dot(oc, oc) - radius * radius;
    const float disc = b * b - c;
    if ( disc < 0.0f )
      continue;

    const float sqrtDisc = std::sqrt(disc);
    float t = -b - sqrtDisc;
    if ( t < 0.0f )
      t = -b + sqrtDisc;
    if ( ( t > 0.0f ) && ( t < nearestDist ) )
    {
      nearestDist = t;
      bestEntity  = entity;
    }
  }

  return bestEntity;
}

void VulkanRenderLabApp::ProcessViewportPicking(
  Framework::AppContext & ioContext,
  const Vec2 &            iViewportPos,
  const Vec2 &            iViewportSize )
{
  if ( !ioContext._Window )
    return;

  ImGuiIO & io = ImGui::GetIO();
  GLFWwindow * win = ioContext._Window.get();
  const bool altDown = ( glfwGetKey(win, GLFW_KEY_LEFT_ALT) == GLFW_PRESS ) ||
                       ( glfwGetKey(win, GLFW_KEY_RIGHT_ALT) == GLFW_PRESS );
  const bool rmbDown = ImGui::IsMouseDown(ImGuiMouseButton_Right);
  const bool mmbDown = ImGui::IsMouseDown(ImGuiMouseButton_Middle);

  if ( ImGui::IsMouseClicked(ImGuiMouseButton_Left) )
  {
    if ( !io.WantCaptureMouse && !ImGuizmo::IsOver() && !ImGuizmo::IsUsing() && !altDown && !rmbDown && !mmbDown )
    {
      _LmbPickArmed    = true;
      _LmbPickPressPos = Vec2(io.MousePos.x, io.MousePos.y);
    }
    else
    {
      _LmbPickArmed = false;
    }
  }

  if ( _LmbPickArmed )
  {
    if ( ImGuizmo::IsUsing() || io.WantCaptureMouse || altDown || rmbDown || mmbDown )
    {
      _LmbPickArmed = false;
    }
    else
    {
      const Vec2 curPos(io.MousePos.x, io.MousePos.y);
      if ( glm::length(curPos - _LmbPickPressPos) > 5.0f )
        _LmbPickArmed = false;
    }
  }

  if ( _LmbPickArmed && ImGui::IsMouseReleased(ImGuiMouseButton_Left) )
  {
    _LmbPickArmed = false;
    if ( !_World.SkinInstances().Empty() )
      _World.UpdateSkinning(_Assets, true);
    const Vec2 clickPos(io.MousePos.x, io.MousePos.y);
    const Core::EntityHandle picked = PickEntityAtScreenPos(clickPos, iViewportPos, iViewportSize);
    _EditorWorkspace.SceneEd().SetSelectedEntity(picked);
  }
}

void VulkanRenderLabApp::CollectSelectedGpuInstances( std::vector<uint32_t> & oInstances ) const
{
  oInstances.clear();
  const Core::EntityHandle root = _EditorWorkspace.SceneEd().GetSelectedEntity();
  if ( !root.IsValid() || !_World.IsAlive(root) )
    return;

  std::vector<Core::EntityHandle> stack;
  stack.push_back(root);
  while ( !stack.empty() )
  {
    const Core::EntityHandle cur = stack.back();
    stack.pop_back();
    if ( !cur.IsValid() || !_World.IsAlive(cur) )
      continue;

    const uint32_t instIdx = _GpuScene.GetInstanceIndex(cur);
    if ( instIdx != 0xFFFFFFFFu )
      oInstances.push_back(instIdx);

    const std::vector<Core::EntityHandle> children = _World.GetChildren(cur);
    for ( Core::EntityHandle child : children )
      stack.push_back(child);
  }
}

void VulkanRenderLabApp::OnUpdate( Framework::AppContext & ioContext, float iDeltaTime )
{
  _LastDeltaTime = std::max(iDeltaTime, 1e-5f);

  // Accumulate frame & GPU pass timings and refresh displayed values at ~4 Hz (every 0.25s)
  _StatsAccumTime += _LastDeltaTime;
  ++_StatsAccumFrames;
  if ( _ActivePipeline == ActivePipeline::HybridDeferred )
  {
    const auto & curTimings = _Deferred.GetLastPassTimings();
    if ( _StatsPassAccum.size() != curTimings.size() )
    {
      _StatsPassAccum = curTimings;
    }
    else
    {
      for ( size_t i = 0u; i < curTimings.size(); ++i )
        _StatsPassAccum[i]._GpuMilliseconds += curTimings[i]._GpuMilliseconds;
    }
  }
  else
  {
    _StatsPassAccum.clear();
  }

  constexpr float kStatsRefreshIntervalSec = 0.25f;
  if ( ( _StatsAccumTime >= kStatsRefreshIntervalSec ) || ( _DisplayFps <= 0.0f ) )
  {
    const float invFrames = 1.0f / static_cast<float>(std::max(1u, _StatsAccumFrames));
    _DisplayFps     = static_cast<float>(_StatsAccumFrames) / std::max(_StatsAccumTime, 1e-5f);
    _DisplayFrameMs = ( _StatsAccumTime * invFrames ) * 1000.0f;

    _DisplayPassTimings = _StatsPassAccum;
    for ( Gpu::PassTiming & pt : _DisplayPassTimings )
      pt._GpuMilliseconds *= static_cast<double>(invFrames);

    _StatsAccumTime   = 0.0f;
    _StatsAccumFrames = 0u;
    _StatsPassAccum.clear();
  }

  FinalizePendingScreenshot(ioContext);

  if ( !_PendingDroppedFiles.empty() )
  {
    const std::string path = _PendingDroppedFiles.back();
    _PendingDroppedFiles.clear();
    if ( !TryHandleDroppedPbrFolder(path) )
      LoadSceneByPath(path);
  }

  if ( _BgState._LoadEnvMapRequested )
  {
    _BgState._LoadEnvMapRequested = false;
    LoadEnvMapByPath(_BgState._RequestedEnvMapPath);
  }

  if ( AdvanceTimeOfDay(_BgState._SkyAtmosphere, iDeltaTime) )
  {
    _PathTracer.ResetAccumulation();
    _OidnTriggeredAtCap = false;
    _SoftSceneDirty     = true;
  }
  if ( _ActivePipeline != ActivePipeline::PathTracer )
  {
    const float prevSkyTime = _BgState._SkyAtmosphere._SkyTimeSeconds;
    AdvanceSkyAnimation(_BgState._SkyAtmosphere, iDeltaTime);
    if ( ( _ActivePipeline == ActivePipeline::SoftwareRasterizer )
      && ( _BgState._SkyAtmosphere._SkyTimeSeconds != prevSkyTime )
      && _SoftRasterizer )
    {
      _SoftSettings._SkyAtmosphere._SkyTimeSeconds = _BgState._SkyAtmosphere._SkyTimeSeconds;
      _SoftRasterizer->Notify(DirtyState::RenderSettings);
    }
  }

  ProcessCameraInput(ioContext, iDeltaTime);

  const float liveAspect = static_cast<float>(std::max(1, ioContext._Width)) / static_cast<float>(std::max(1, ioContext._Height));
  const float liveHFovRad = _Camera.GetFOV();
  const float liveVFovRad = ( liveAspect > 1.0f )
    ? ( 2.0f * std::atan(std::tan(liveHFovRad * 0.5f) / liveAspect) )
    : ( 2.0f * std::atan(std::tan(liveHFovRad * 0.5f) * liveAspect) );
  float liveNear = 0.1f;
  float liveFar  = 200.0f;
  _Camera.GetZNearFar(liveNear, liveFar);
  liveNear = std::max(0.005f, liveNear);
  liveFar  = std::max(liveNear + 1.0f, liveFar);
  Mat4x4 liveView(1.0f);
  _Camera.ComputeLookAtMatrix(liveView);
  Mat4x4 liveProj(1.0f);
  if ( _Camera.IsOrthographic() )
  {
    const float halfH = _Camera.GetOrthographicHeight() * 0.5f;
    const float halfW = halfH * liveAspect;
    liveProj = glm::orthoRH_ZO(-halfW, halfW, -halfH, halfH, liveNear, liveFar);
  }
  else
  {
    liveProj = glm::perspectiveRH_ZO(liveVFovRad, liveAspect, liveNear, liveFar);
  }
  liveProj[1][1] *= -1.0f; // Vulkan NDC Y-down
  const Mat4x4 liveViewProj = liveProj * liveView;

  const Framework::LodRuntimeSettings & lodCfg = _EditorWorkspace.LodEd().Settings();
  const Vec3   evalViewerPos = lodCfg._FreezeReferenceCamera ? lodCfg._FrozenViewerPos : _Camera.GetPos();
  const Mat4x4 evalViewProj  = lodCfg._FreezeReferenceCamera ? lodCfg._FrozenViewProj  : liveViewProj;

  _World.SnapshotPreviousTransforms();
  if ( lodCfg._EnableAnimationLod )
    _World.UpdateAnimationsLod(iDeltaTime, _Assets, evalViewerPos, &evalViewProj, lodCfg._AnimLodSettings);
  else
    _World.UpdateAnimations(iDeltaTime, _Assets);
  _World.UpdateTransformHierarchy();
  _World.UpdateLodGroups(
    evalViewerPos,
    lodCfg._HysteresisRatio,
    lodCfg._GlobalDistanceScale,
    lodCfg._GlobalForcedLevel,
    lodCfg._EnableDistanceCulling);
  _World.UpdateSkinning(_Assets, _SoftScene != nullptr);

  // Resolve Skinned RT BLAS policy (Auto switches to FastBindPoseProxy for large animated crowds)
  const uint32_t skinInstCount = _World.SkinInstances().Size();
  if ( skinInstCount > 0u )
  {
    Render::SkinnedAccelMode desiredMode = Render::SkinnedAccelMode::FastBindPoseProxy;
    if ( lodCfg._SkinnedBlasPolicy == Framework::SkinnedBlasPolicy::ExactPosedBlas )
      desiredMode = Render::SkinnedAccelMode::ExactPosedBlas;
    else if ( lodCfg._SkinnedBlasPolicy == Framework::SkinnedBlasPolicy::Auto )
      desiredMode = ( skinInstCount <= lodCfg._AutoCrowdThreshold )
        ? Render::SkinnedAccelMode::ExactPosedBlas
        : Render::SkinnedAccelMode::FastBindPoseProxy;

    // PathTracer has no raster pass: primary visibility comes from the BLAS, so a
    // bind-pose proxy would freeze silhouettes while posed normals still shade.
    if ( _ActivePipeline == ActivePipeline::PathTracer )
      desiredMode = Render::SkinnedAccelMode::ExactPosedBlas;

    if ( desiredMode != _Accel.GetSkinnedAccelMode() )
    {
      _Accel.SetSkinnedAccelMode(desiredMode);
      _NeedFullAccelBuild = true;
    }
  }

  Framework::TelemetryCounters counters;
  if ( _Particles.IsInitialized() )
  {
    _Particles.EmitFromWorld(_World, &_Assets, iDeltaTime);
    _Particles.Step(iDeltaTime);
    counters._ActiveParticles = _Particles.ActiveParticleCount();
  }
  const Framework::LodTelemetrySnapshot lodTele = Framework::LodEditorPanel::ComputeTelemetry(_World, _Assets);
  for ( uint32_t t = 0u; t < 4u; ++t )
    counters._LodCounts[t] = lodTele._TierCounts[t];
  counters._VisibleInstances = ( _ActivePipeline == ActivePipeline::HybridDeferred ) ? _Deferred.GetLastVisibleInstanceCount() : lodTele._LodEntityCount + lodTele._StaticEntityCount;
  counters._CulledInstances  = ( _ActivePipeline == ActivePipeline::HybridDeferred ) ? _Deferred.GetLastCulledInstanceCount() : lodTele._DistanceCulledCount;
  _EditorWorkspace.Telemetry().SetCounters(counters);

  _EditorWorkspace.Telemetry().RecordFrame(
    _LastDeltaTime * 1000.0f,
    ( _ActivePipeline == ActivePipeline::HybridDeferred ) ? _Deferred.GetLastPassTimings() : std::vector<Gpu::PassTiming>{});

  Render::FramePacket pkt;
  _Extractor.Extract(_World, _Assets, pkt);

  const bool geomChanged = pkt.HasGeometryOrInstanceChanges();
  const bool matChanged  = pkt.HasMaterialOrTextureChanges();
  const bool envChanged  = !pkt._DirtyEnvMaps.empty();

  if ( geomChanged || matChanged || envChanged || pkt._LightsDirty || _NeedFullAccelBuild || _NeedTlasUpdate )
  {
    _GpuScene.SyncFromFramePacket(pkt, _Assets, &_World);
    const bool useExactSkinnedBlas = ( _Accel.GetSkinnedAccelMode() == Render::SkinnedAccelMode::ExactPosedBlas );
    const bool hasActiveSkinJobs   = ( _GpuScene.GetActiveSkinJobCount() > 0u );
    if ( hasActiveSkinJobs && useExactSkinnedBlas )
      _GpuScene.ExecutePendingSkinningImmediate();

    if ( !pkt._DirtyMeshes.empty() || _NeedFullAccelBuild )
    {
      _Accel.Build(_GpuScene, nullptr, true);
      _NeedFullAccelBuild = false;
      _NeedTlasUpdate     = false;
    }
    else if ( hasActiveSkinJobs && useExactSkinnedBlas )
    {
      _Accel.BuildExactSkinnedBlas(_GpuScene);
      _NeedTlasUpdate = false;
    }
    else if ( geomChanged || _NeedTlasUpdate )
    {
      _Accel.UpdateTlas(_GpuScene);
      _NeedTlasUpdate = false;
    }

    if ( _SoftScene )
      _SoftExtractor.SyncToLegacyScene(pkt, _World, _Assets, *_SoftScene, _SoftRasterizer.get());

    _SoftSceneDirty = true;
    _PathTracer.ResetAccumulation();
    _OidnTriggeredAtCap = false;
  }
}

// ----------------------------------------------------------------------------
// Rendering Stats Panel
// ----------------------------------------------------------------------------

void VulkanRenderLabApp::DrawRenderStatsPanel( const Framework::AppContext & iContext )
{
  if ( !_ShowStatsPanel )
    return;

  ImGui::SetNextWindowPos(ImVec2(12.0f, 564.0f), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(ImVec2(370.0f, 320.0f), ImGuiCond_FirstUseEver);

  if ( !ImGui::Begin("Rendering Stats", &_ShowStatsPanel) )
  {
    ImGui::End();
    return;
  }

  RenderStatsUI::DrawFrameRateGraph(_StatsUiState, static_cast<double>(_DisplayFps), static_cast<double>(_LastDeltaTime), _PresentedFrames);

  ImGui::Separator();
  const char * modeLabel = "Hybrid RT Deferred";
  if ( _ActivePipeline == ActivePipeline::PathTracer )
    modeLabel = "Compute PathTracer";
  else if ( _ActivePipeline == ActivePipeline::SoftwareRasterizer )
    modeLabel = "CPU SoftwareRasterizer";

  ImGui::Text("Renderer: %s", modeLabel);
  ImGui::Text("Window: %d x %d | Internal: %u x %u (%.2fx)",
    iContext._Width, iContext._Height, _LastRenderWidth, _LastRenderHeight, _RenderScale);
  ImGui::Text("FPS: %.1f | Frame Time: %.2f ms | Frames: %u", _DisplayFps, _DisplayFrameMs, _PresentedFrames);

  ImGui::Separator();
  ImGui::Text("Scene: %u entities | %u meshes | %u inst | %u mats | %u lights",
    _World.EntityCount(),
    _GpuScene.GetMeshCount(),
    _GpuScene.GetInstanceCount(),
    _Assets.MaterialCount(),
    _GpuScene.GetLightCount());

  if ( _ActivePipeline == ActivePipeline::HybridDeferred )
  {
    if ( !_DisplayPassTimings.empty() )
    {
      ImGui::Separator();
      ImGui::Text("GPU Pass Timings (avg):");
      for ( const Gpu::PassTiming & pt : _DisplayPassTimings )
        ImGui::BulletText("%s: %.3f ms", pt._Name.c_str(), pt._GpuMilliseconds);
    }
  }
  else if ( _ActivePipeline == ActivePipeline::PathTracer )
  {
    ImGui::Separator();
    ImGui::Text("Accumulated Frames: %u / %u %s",
      _PathTracer.GetAccumulatedFrames(),
      _PtMaxSamples,
      _PathTracer.HasDenoisedFilm() ? "[OIDN Denoised]" : "");
  }
  else if ( ( _ActivePipeline == ActivePipeline::SoftwareRasterizer ) && _SoftRasterizer )
  {
    const SoftwareRasterizerStats & st = _SoftRasterizer->GetStats();
    ImGui::Separator();
    ImGui::Text("SIMD: %s | Tile: %u", _SoftRasterizer->GetSIMDMode(), _SoftRasterizer->GetTileSize());
    ImGui::Text("Triangles: %llu in / %llu binned",
      static_cast<unsigned long long>(st._InputTriangles),
      static_cast<unsigned long long>(st._BinnedTriangles));
    ImGui::Text("Shaded Pixels: %llu", static_cast<unsigned long long>(st._ShadedPixels));
  }

  ImGui::End();
}

// ----------------------------------------------------------------------------
// ImGui + ImGuizmo Workbench UI
// ----------------------------------------------------------------------------

void VulkanRenderLabApp::OnRenderUI( Framework::AppContext & ioContext )
{
  ImGuizmo::BeginFrame();

  if ( ImGui::BeginMainMenuBar() )
  {
    if ( ImGui::BeginMenu("File") )
    {
      if ( ImGui::MenuItem("Open Scene / Asset...") )
        OpenSceneDialog();
      if ( ImGui::MenuItem("Save Screenshot (PNG)") )
        _ScreenshotRequested = true;
      ImGui::Separator();
      if ( ImGui::MenuItem("Exit", "Esc") )
        ioContext._ShouldQuit = true;
      ImGui::EndMenu();
    }
    if ( ImGui::BeginMenu("Renderer") )
    {
      if ( ImGui::MenuItem("Vulkan Hybrid RT Deferred", nullptr, _ActivePipeline == ActivePipeline::HybridDeferred) )
        _ActivePipeline = ActivePipeline::HybridDeferred;
      if ( ImGui::MenuItem("Vulkan Compute PathTracer", nullptr, _ActivePipeline == ActivePipeline::PathTracer) )
      {
        _ActivePipeline = ActivePipeline::PathTracer;
        _PathTracer.ResetAccumulation();
        _OidnTriggeredAtCap = false;
      }
      if ( ImGui::MenuItem("CPU SoftwareRasterizer", nullptr, _ActivePipeline == ActivePipeline::SoftwareRasterizer) )
        _ActivePipeline = ActivePipeline::SoftwareRasterizer;
      ImGui::EndMenu();
    }
    if ( ImGui::BeginMenu("Panels") )
    {
      ImGui::MenuItem("Vulkan Workbench", nullptr, &_ShowWorkbenchPanel);
      ImGui::MenuItem("Rendering Stats", nullptr, &_ShowStatsPanel);
      ImGui::MenuItem("Material Preview (Sphere)", nullptr, &_ShowMaterialPreviewPanel);
      ImGui::Separator();
      ImGui::MenuItem("Materials", nullptr, &_ShowMaterialsPanel);
      ImGui::MenuItem("Background", nullptr, &_ShowBackgroundPanel);
      ImGui::MenuItem("Lights", nullptr, &_ShowLightsPanel);
      ImGui::MenuItem("Camera", nullptr, &_ShowCameraPanel);
      ImGui::MenuItem("Animation", nullptr, &_ShowAnimationPanel);
      ImGui::Separator();
      ImGui::MenuItem("Scene Hierarchy & Inspector", nullptr, &_ShowEditorPanels);
      bool showGreybox = _EditorWorkspace.SceneEd().GetShowGreyboxPalette();
      if ( ImGui::MenuItem("Greybox Brush Palette", nullptr, &showGreybox) )
        _EditorWorkspace.SceneEd().SetShowGreyboxPalette(showGreybox);
      ImGui::MenuItem("Particle Editor (.vfx.json)", nullptr, &_EditorWorkspace._ShowParticleEd);
      ImGui::MenuItem("Animation Editor (Sockets/Events)", nullptr, &_EditorWorkspace._ShowAnimationEd);
      ImGui::MenuItem("LOD Manager", nullptr, &_EditorWorkspace._ShowLodEd);
      ImGui::MenuItem("Debug Telemetry (F3)", nullptr, &_EditorWorkspace._ShowTelemetry);
      ImGui::EndMenu();
    }

    ImGui::Separator();
    const Gpu::DeviceFeatures & feat = ioContext._GpuDevice->GetFeatures();
    ImGui::TextDisabled("Vulkan %u.%u | %s | %.1f FPS (%.2f ms)",
      feat._ApiVersionMajor,
      feat._ApiVersionMinor,
      feat._DeviceName.c_str(),
      _DisplayFps,
      _DisplayFrameMs);

    ImGui::EndMainMenuBar();
  }

  // Transparent central dockspace below the main menu bar so all panels can be docked to edges or tabbed together
  ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);

  if ( _ShowWorkbenchPanel )
  {
    ImGui::SetNextWindowPos(ImVec2(12.0f, 32.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(370.0f, 520.0f), ImGuiCond_FirstUseEver);
    if ( ImGui::Begin("RenderLab - Vulkan 1.3 Workbench", &_ShowWorkbenchPanel) )
    {
      // Scene selector
      if ( !_SceneNames.empty() )
      {
        const char * preview = ( _CurrentSceneIdx >= 0 && _CurrentSceneIdx < static_cast<int>(_SceneNames.size()) )
          ? _SceneNames[static_cast<size_t>(_CurrentSceneIdx)].c_str()
          : "<Custom File>";
        if ( ImGui::BeginCombo("Scene", preview) )
        {
          for ( int i = 0; i < static_cast<int>(_SceneNames.size()); ++i )
          {
            const bool selected = ( i == _CurrentSceneIdx );
            if ( ImGui::Selectable(_SceneNames[static_cast<size_t>(i)].c_str(), selected) )
            {
              _CurrentSceneIdx = i;
              LoadSceneByPath(_SceneFiles[static_cast<size_t>(i)]);
            }
            if ( selected )
              ImGui::SetItemDefaultFocus();
          }
          ImGui::EndCombo();
        }
      }

      if ( ImGui::Button("Open File...") )
        OpenSceneDialog();
      ImGui::SameLine();
      if ( ImGui::Button("Screenshot") )
        _ScreenshotRequested = true;
      ImGui::SameLine();
      if ( ImGui::Button("Material Preview...") )
      {
        _ShowMaterialPreviewPanel = true;
        if ( _MatPreviewFolders.empty() )
          DiscoverPbrMaterialFolders(_MatPreviewRootDir);
      }

      if ( !_StatusMessage.empty() )
        ImGui::TextWrapped("%s", _StatusMessage.c_str());

      ImGui::Separator();

      // 3-Renderer selector (zero scene reload for Vulkan pipelines!)
      int mode = static_cast<int>(_ActivePipeline);
      if ( ImGui::RadioButton("Hybrid Deferred", mode == 0) )
        _ActivePipeline = ActivePipeline::HybridDeferred;
      ImGui::SameLine();
      if ( ImGui::RadioButton("PathTracer", mode == 1) )
      {
        if ( _ActivePipeline != ActivePipeline::PathTracer )
        {
          _ActivePipeline = ActivePipeline::PathTracer;
          _PathTracer.ResetAccumulation();
          _OidnTriggeredAtCap = false;
        }
      }
      ImGui::SameLine();
      if ( ImGui::RadioButton("Software", mode == 2) )
        _ActivePipeline = ActivePipeline::SoftwareRasterizer;

      ImGui::Separator();

      // Shared Display & Resolution Scaling settings
      ImGui::SliderFloat("Exposure", &_Exposure, 0.05f, 8.0f, "%.2f");
      ImGui::Checkbox("ACES Tone Mapping", &_ToneMapping);
      if ( ImGui::Checkbox("Show Lights", &_ShowLights) )
      {
        _PathTracer.ResetAccumulation();
        _OidnTriggeredAtCap = false;
      }
      ImGui::Checkbox("Selection Outline", &_OutlineSettings._Enabled);
      if ( ioContext._GpuSwapchain )
      {
        bool vsync = ioContext._GpuSwapchain->IsVSyncEnabled();
        if ( ImGui::Checkbox("VSync", &vsync) )
          ioContext._GpuSwapchain->SetVSync(vsync);
      }
      if ( ImGui::SliderFloat("Render Scale", &_RenderScale, 0.25f, 2.0f, "%.2fx") )
      {
        _PathTracer.ResetAccumulation();
        _OidnTriggeredAtCap = false;
      }

      if ( ( _ActivePipeline != ActivePipeline::SoftwareRasterizer ) &&
           ( _Dlss.IsDlssSrSupported() || _Dlss.IsDlssRrSupported() ) )
      {
        static const char * kDlssModes[] = { "Off", "DLAA (Native)", "Quality", "Balanced", "Performance", "Ultra Performance" };
        int dlssIdx = std::clamp(static_cast<int>(_DlssMode), 0, 5);
        if ( ImGui::Combo("NVIDIA DLSS", &dlssIdx, kDlssModes, 6) )
        {
          _DlssMode = static_cast<DlssMode>(dlssIdx);
          _PathTracer.ResetAccumulation();
          _OidnTriggeredAtCap = false;
        }
        if ( _Dlss.IsDlssRrSupported() && ( _DlssMode != DlssMode::Off ) )
        {
          if ( ImGui::Checkbox("DLSS Ray Reconstruction", &_DlssRayReconstruction) )
          {
            _PathTracer.ResetAccumulation();
            _OidnTriggeredAtCap = false;
          }
        }
      }

      ImGui::Separator();

      const char * backendItems[] = { "Auto (Prefer HW RayQuery)", "Hardware VK_KHR_ray_query", "Compute Shader BVH" };

      if ( _ActivePipeline == ActivePipeline::HybridDeferred )
      {
        ImGui::Text("Hybrid RT Deferred Settings");
        ImGui::Checkbox("RT Shadows", &_HybridSettings._EnableRtShadows);
        ImGui::Checkbox("RT Diffuse GI & Reflections", &_HybridSettings._EnableRtGiReflections);
        if ( _HybridSettings._EnableRtGiReflections )
        {
          int giSpp = static_cast<int>(_HybridSettings._GiSamplesPerPixel);
          if ( ImGui::SliderInt("GI Rays / Pixel", &giSpp, 1, 4) )
            _HybridSettings._GiSamplesPerPixel = static_cast<uint32_t>(giSpp);
        }
        const bool dlssRrActive = ( _DlssMode != DlssMode::Off )
          && _DlssRayReconstruction
          && _Dlss.IsDlssRrSupported()
          && ( _HybridSettings._EnableRtShadows || _HybridSettings._EnableRtGiReflections );
        ImGui::Checkbox("Edge-Stopping Denoiser (SVGF)", &_HybridSettings._EnableDenoiser);
        if ( dlssRrActive )
          ImGui::TextDisabled("  (Bypassed: NVIDIA DLSS-RR denoising active)");

        int rtBackend = static_cast<int>(_HybridSettings._RtBackend);
        if ( ImGui::Combo("RT Backend", &rtBackend, backendItems, 3) )
          _HybridSettings._RtBackend = static_cast<Render::RayTraceBackend>(rtBackend);
      }
      else if ( _ActivePipeline == ActivePipeline::PathTracer )
      {
        ImGui::Text("Unified Compute PathTracer");

        int rtBackend = static_cast<int>(_PtSettings._Backend);
        if ( ImGui::Combo("RT Backend", &rtBackend, backendItems, 3) )
        {
          _PtSettings._Backend = static_cast<Render::RayTraceBackend>(rtBackend);
          _PathTracer.ResetAccumulation();
          _OidnTriggeredAtCap = false;
        }

        int bounces = static_cast<int>(_PtSettings._MaxBounces);
        if ( ImGui::SliderInt("Max Bounces", &bounces, 1, 12) )
        {
          _PtSettings._MaxBounces = static_cast<uint32_t>(bounces);
          _PathTracer.ResetAccumulation();
          _OidnTriggeredAtCap = false;
        }

        int spf = static_cast<int>(_PtSettings._SamplesPerFrame);
        if ( ImGui::SliderInt("Samples / Frame", &spf, 1, 8) )
        {
          _PtSettings._SamplesPerFrame = static_cast<uint32_t>(spf);
          _PathTracer.ResetAccumulation();
          _OidnTriggeredAtCap = false;
        }

        int maxSpp = static_cast<int>(_PtMaxSamples);
        if ( ImGui::SliderInt("Target Frames", &maxSpp, 1, 4096) )
          _PtMaxSamples = static_cast<uint32_t>(maxSpp);

        const Render::RayTraceBackend activeBackend = _PathTracer.ResolveBackend(_PtSettings._Backend, _Accel);
        ImGui::Text("Active Tracer: %s",
          ( activeBackend == Render::RayTraceBackend::HardwareRayQuery ) ? "VK_KHR_ray_query (HW)" : "ComputeBvhTracer");
        ImGui::Text("Accumulated Frames: %u / %u %s",
          _PathTracer.GetAccumulatedFrames(),
          _PtMaxSamples,
          _PathTracer.HasDenoisedFilm() ? "[OIDN Denoised]" : "");

        if ( ImGui::Button("Reset Accumulation") )
        {
          _PathTracer.ResetAccumulation();
          _OidnTriggeredAtCap = false;
        }

        if ( Render::OidnDenoiser::IsAvailable() )
        {
          ImGui::SameLine();
          if ( ImGui::Button("Denoise Now (OIDN 2.5)") )
          {
            std::string oidnErr;
            if ( !_PathTracer.RunOidnDenoiseOnGpuFilm(&oidnErr) )
              _StatusMessage = "OIDN error: " + oidnErr;
            else
              _StatusMessage = "OIDN 2.5 denoise applied.";
          }
          ImGui::Checkbox("Auto-Denoise with OIDN at Target", &_PtAutoOidn);
        }
      }
      else if ( _ActivePipeline == ActivePipeline::SoftwareRasterizer )
      {
        ImGui::Text("CPU SoftwareRasterizer Settings");
        const int maxThreads = static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
        int threads = static_cast<int>(std::clamp(_SoftNbThreads, 1u, static_cast<uint32_t>(maxThreads)));
        if ( ImGui::SliderInt("Worker Threads", &threads, 1, maxThreads) )
        {
          _SoftNbThreads = static_cast<uint32_t>(threads);
          _SoftSettings._NbThreads = _SoftNbThreads;
          if ( _SoftRasterizer )
            _SoftRasterizer->Notify(DirtyState::RenderSettings);
        }

        if ( _SoftRasterizer )
        {
          bool simd = _SoftRasterizer->GetEnableSIMD();
          if ( ImGui::Checkbox("Enable SIMD", &simd) )
            _SoftRasterizer->SetEnableSIMD(simd);

          bool culling = _SoftRasterizer->GetEnableFrustumCulling();
          if ( ImGui::Checkbox("Frustum Culling", &culling) )
            _SoftRasterizer->SetEnableFrustumCulling(culling);

          bool incr = _SoftRasterizer->GetEnableIncrementalRefresh();
          if ( ImGui::Checkbox("Incremental Refresh", &incr) )
            _SoftRasterizer->SetEnableIncrementalRefresh(incr);

          int tile = static_cast<int>(_SoftRasterizer->GetTileSize());
          if ( ImGui::SliderInt("Tile Size", &tile, 16, 128) )
          {
            tile = std::clamp(((tile + 4) / 8) * 8, 16, 128);
            _SoftRasterizer->SetTileSize(static_cast<unsigned int>(tile));
          }
        }
        else
        {
          ImGui::TextDisabled("Initializing CPU rasterizer on next frame...");
        }
      }
    }
    ImGui::End();
  }

  // Rendering Stats & PBR Material Preview panels
  DrawRenderStatsPanel(ioContext);
  DrawMaterialPreviewPanel();

  // Reusable Framework Editor Panels (Materials, Background, Lights, Camera, Animation)
  Framework::EditorPanelFlags panelFlags;
  Core::EntityHandle selectedEntity = _EditorWorkspace.SceneEd().GetSelectedEntity();

  panelFlags.Merge(_EditorPanels.DrawMaterialsPanel(_ShowMaterialsPanel, _World, _Assets, selectedEntity));
  panelFlags.Merge(_EditorPanels.DrawBackgroundPanel(_ShowBackgroundPanel, _BgState));
  panelFlags.Merge(_EditorPanels.DrawLightsPanel(_ShowLightsPanel, _World, selectedEntity, &_ShowLights));
  panelFlags.Merge(_EditorPanels.DrawCameraPanel(_ShowCameraPanel, _Camera, _CamState));
  panelFlags.Merge(_EditorPanels.DrawAnimationPanel(_ShowAnimationPanel, _World, _Assets, _AnimState));

  if ( selectedEntity != _EditorWorkspace.SceneEd().GetSelectedEntity() )
    _EditorWorkspace.SceneEd().SetSelectedEntity(selectedEntity);

  if ( panelFlags._TransparencyChanged )
    _NeedTlasUpdate = true;
  if ( panelFlags._WorldModified || panelFlags._AssetsModified || panelFlags._CameraModified || panelFlags._BackgroundModified )
  {
    _PathTracer.ResetAccumulation();
    _OidnTriggeredAtCap = false;
    _SoftSceneDirty = true;
  }

  // Unified EditorWorkspace (dockspace already drawn above; sync visibility flags & hotkeys)
  _EditorWorkspace._ShowDockspace   = false;
  _EditorWorkspace._ShowSceneEditor = _ShowEditorPanels;
  const Framework::SceneEditorResult edRes = _EditorWorkspace.DrawWorkspace(
    _World,
    _Assets,
    _Particles.IsInitialized() ? &_Particles : nullptr,
    _LastDeltaTime);
  if ( edRes._WorldLoaded )
  {
    SyncLoadedCameraAndLights();
    if ( _SoftRasterizer )
    {
      _SoftRasterizer->Done();
      _SoftRasterizer.reset();
    }
    _SoftScene.reset();
    _SoftExtractor.ResetLegacyMapping();
    _NeedFullAccelBuild = true;
    _SoftSceneDirty     = true;
    _PathTracer.ResetAccumulation();
    _OidnTriggeredAtCap = false;
  }
  else if ( edRes._WorldModified || edRes._AssetsModified )
  {
    _NeedTlasUpdate = true;
    _SoftSceneDirty = true;
    _PathTracer.ResetAccumulation();
    _OidnTriggeredAtCap = false;
  }

  // Gizmo mode modifiers: Default = Translate, Left Ctrl = Scale, Left Shift = Rotate
  if ( !ImGuizmo::IsUsing() && ioContext._Window && !ImGui::GetIO().WantCaptureKeyboard )
  {
    GLFWwindow * win = ioContext._Window.get();
    const bool lctrlDown  = ( glfwGetKey(win, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS );
    const bool lshiftDown = ( glfwGetKey(win, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS );

    if ( lctrlDown )
    {
      _EditorWorkspace.SceneEd().SetGizmoOperation(Framework::GizmoOperation::Scale);
      _GizmoModifierActive = true;
    }
    else if ( lshiftDown )
    {
      _EditorWorkspace.SceneEd().SetGizmoOperation(Framework::GizmoOperation::Rotate);
      _GizmoModifierActive = true;
    }
    else if ( _GizmoModifierActive )
    {
      _EditorWorkspace.SceneEd().SetGizmoOperation(Framework::GizmoOperation::Translate);
      _GizmoModifierActive = false;
    }
  }

  // 3D viewport ImGuizmo (drawn whenever any entity is selected, even if Hierarchy/Inspector are closed)
  const ImGuiViewport * mainVp = ImGui::GetMainViewport();
  const Vec2 vpPos(mainVp ? mainVp->Pos.x : 0.0f, mainVp ? mainVp->Pos.y : 0.0f);
  const Vec2 vpSize(
    mainVp ? mainVp->Size.x : static_cast<float>(ioContext._Width),
    mainVp ? mainVp->Size.y : static_cast<float>(ioContext._Height));
  const float aspect = ( vpSize.y > 0.0f ) ? ( vpSize.x / vpSize.y ) : 1.0f;

  Mat4x4 view(1.0f);
  Mat4x4 proj(1.0f);
  _Camera.ComputeLookAtMatrix(view);
  _Camera.ComputeProjMatrix(aspect, proj);

  if ( _EditorWorkspace.SceneEd().DrawGizmo(_World, view, proj, vpPos, vpSize, _Camera.IsOrthographic()) )
  {
    _NeedTlasUpdate = true;
    _SoftSceneDirty = true;
    _PathTracer.ResetAccumulation();
    _OidnTriggeredAtCap = false;
  }

  // Dedicated LOD Manager panel & non-destructive 3D debug overlays (Vulkan Y-down projection)
  {
    const float hFovRad = _Camera.GetFOV();
    const float vFovRad = ( aspect > 1.0f )
      ? ( 2.0f * std::atan(std::tan(hFovRad * 0.5f) / aspect) )
      : ( 2.0f * std::atan(std::tan(hFovRad * 0.5f) * aspect) );
    float zNear = 0.1f;
    float zFar  = 200.0f;
    _Camera.GetZNearFar(zNear, zFar);
    zNear = std::max(0.005f, zNear);
    zFar  = std::max(zNear + 1.0f, zFar);
    Mat4x4 vulkanProj(1.0f);
    if ( _Camera.IsOrthographic() )
    {
      const float halfH = _Camera.GetOrthographicHeight() * 0.5f;
      const float halfW = halfH * aspect;
      vulkanProj = glm::orthoRH_ZO(-halfW, halfW, -halfH, halfH, zNear, zFar);
    }
    else
    {
      vulkanProj = glm::perspectiveRH_ZO(vFovRad, aspect, zNear, zFar);
    }
    vulkanProj[1][1] *= -1.0f; // Vulkan NDC Y-down
    const Mat4x4 vulkanViewProj = vulkanProj * view;

    Core::EntityHandle lodSelected = _EditorWorkspace.SceneEd().GetSelectedEntity();
    if ( _EditorWorkspace.LodEd().Draw(
           _EditorWorkspace._ShowLodEd,
           _World,
           _Assets,
           lodSelected,
           _Camera.GetPos(),
           glm::normalize(_Camera.GetForward()),
           vulkanViewProj) )
    {
      _NeedTlasUpdate     = true;
      _SoftSceneDirty     = true;
      _PathTracer.ResetAccumulation();
      _OidnTriggeredAtCap = false;
    }
    if ( lodSelected != _EditorWorkspace.SceneEd().GetSelectedEntity() )
      _EditorWorkspace.SceneEd().SetSelectedEntity(lodSelected);

    const Framework::LodRuntimeSettings & lodCfg = _EditorWorkspace.LodEd().Settings();
    const Vec3 evalViewerPos = lodCfg._FreezeReferenceCamera ? lodCfg._FrozenViewerPos : _Camera.GetPos();
    if ( _DebugDraw.IsInitialized() )
      _DebugDraw.Clear();
    _EditorWorkspace.LodEd().EmitDebugOverlays(_World, _Assets, _DebugDraw, evalViewerPos, vulkanViewProj, vpPos, vpSize);
  }

  // Viewport left-click entity picking (runs after DrawGizmo so ImGuizmo::IsOver/IsUsing are current)
  ProcessViewportPicking(ioContext, vpPos, vpSize);
}

// ----------------------------------------------------------------------------
// Vulkan 1.3 Frame Recording
// ----------------------------------------------------------------------------

void VulkanRenderLabApp::OnRenderVulkan( Framework::AppContext & ioContext, Gpu::RenderGraph & ioGraph )
{
  const uint32_t w = static_cast<uint32_t>(std::max(1, ioContext._Width));
  const uint32_t h = static_cast<uint32_t>(std::max(1, ioContext._Height));
  const uint32_t rw = std::max(64u, static_cast<uint32_t>(std::lround(static_cast<float>(w) * _RenderScale)));
  const uint32_t rh = std::max(64u, static_cast<uint32_t>(std::lround(static_cast<float>(h) * _RenderScale)));
  _LastRenderWidth  = rw;
  _LastRenderHeight = rh;

  const float aspect = static_cast<float>(w) / static_cast<float>(h);

  // RTRT::Camera::_FOV is horizontal FOV in radians; convert to vertical FOV for projection & raygen
  const float hFovRad = _Camera.GetFOV();
  const float vFovRad = ( aspect > 1.0f )
    ? ( 2.0f * std::atan(std::tan(hFovRad * 0.5f) / aspect) )
    : ( 2.0f * std::atan(std::tan(hFovRad * 0.5f) * aspect) );

  auto scheduleGpuScreenshot = [&]( Gpu::TextureHandle iShotTex, Gpu::Format iFmt ) {
    Gpu::BufferDesc bd;
    bd._Size        = static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4u;
    bd._Usage       = Gpu::BufferUsage::TransferDst;
    bd._MemoryUsage = Gpu::MemoryUsage::GpuToCpu;
    bd._DebugName   = "ScreenshotReadback";
    _PendingShotTex    = iShotTex;
    _PendingShotBuf    = ioContext._GpuDevice->CreateBuffer(bd);
    _PendingShotWidth  = w;
    _PendingShotHeight = h;
    _PendingShotFormat = iFmt;

    if ( _PendingShotBuf.IsValid() )
    {
      Gpu::TextureHandle srcTex = _PendingShotTex;
      Gpu::BufferHandle  dstBuf = _PendingShotBuf;
      ioGraph.AddTransferPass(
        "Screenshot_Readback",
        {
          Gpu::PassResourceAccess::ReadTexture(srcTex, Gpu::ResourceState::TransferSrc),
          Gpu::PassResourceAccess::WriteBuffer(dstBuf, Gpu::ResourceState::TransferDst)
        },
        [srcTex, dstBuf]( Gpu::CommandList & ioCmd ) {
          ioCmd.CopyTextureToBuffer(srcTex, dstBuf, 0u);
        });
    }
  };

  if ( _ActivePipeline == ActivePipeline::HybridDeferred )
  {
    const bool useDlssRr = ( _DlssMode != DlssMode::Off )
      && _DlssRayReconstruction
      && _Dlss.IsDlssRrSupported()
      && ( _HybridSettings._EnableRtShadows || _HybridSettings._EnableRtGiReflections );
    const bool useDlss = ( _DlssMode != DlssMode::Off ) && ( useDlssRr || _Dlss.IsDlssSrSupported() );
    uint32_t defRenderW = rw;
    uint32_t defRenderH = rh;
    if ( useDlss )
    {
      const Render::DlssOptimalSettings opt = _Dlss.QueryOptimalSettings(w, h, _DlssMode, useDlssRr);
      defRenderW = opt._RenderWidth;
      defRenderH = opt._RenderHeight;
      _LastRenderWidth  = defRenderW;
      _LastRenderHeight = defRenderH;
    }

    Mat4x4 view(1.0f);
    _Camera.ComputeLookAtMatrix(view);
    float zNear = 0.1f;
    float zFar  = 200.0f;
    _Camera.GetZNearFar(zNear, zFar);
    zNear = std::max(0.005f, zNear);
    zFar  = std::max(zNear + 1.0f, zFar);

    Mat4x4 proj(1.0f);
    if ( _Camera.IsOrthographic() )
    {
      const float halfH = _Camera.GetOrthographicHeight() * 0.5f;
      const float halfW = halfH * aspect;
      proj = glm::orthoRH_ZO(-halfW, halfW, -halfH, halfH, zNear, zFar);
    }
    else
    {
      proj = glm::perspectiveRH_ZO(vFovRad, aspect, zNear, zFar);
    }
    proj[1][1] *= -1.0f; // Vulkan NDC Y-down

    const Mat4x4 unjitViewProj = proj * view;

    Vec2 jitterPx(0.0f);
    Mat4x4 jitteredProj = proj;
    if ( useDlss )
    {
      jitterPx = Render::DlssUpscaler::ComputeHaltonJitter(_PresentedFrames, defRenderW, w);
      const float jNdcX = ( 2.0f * jitterPx.x ) / static_cast<float>(defRenderW);
      const float jNdcY = ( 2.0f * jitterPx.y ) / static_cast<float>(defRenderH);
      if ( _Camera.IsOrthographic() )
      {
        jitteredProj[3][0] += jNdcX;
        jitteredProj[3][1] += jNdcY;
      }
      else
      {
        jitteredProj[2][0] -= jNdcX;
        jitteredProj[2][1] -= jNdcY;
      }
    }

    const Mat4x4 viewProj = jitteredProj * view;
    const bool dlssReset = ( _LastDlssMode != _DlssMode ) || ( _LastDlssRr != useDlssRr );
    _LastDlssMode = _DlssMode;
    _LastDlssRr   = useDlssRr;

    Render::DeferredCameraData cam;
    cam._ViewProj           = viewProj;
    cam._InvViewProj        = glm::inverse(viewProj);
    cam._PrevViewProj       = _PrevViewProjValid ? _PrevViewProj : unjitViewProj;
    cam._UnjitteredViewProj = unjitViewProj;
    cam._ViewMatrix         = view;
    cam._ProjMatrix         = proj;
    cam._CameraPos          = _Camera.GetPos();
    cam._CameraRight        = glm::normalize(_Camera.GetRight());
    cam._CameraUp           = glm::normalize(_Camera.GetUp());
    cam._CameraForward      = glm::normalize(_Camera.GetForward());
    cam._Near               = zNear;
    cam._Far                = zFar;
    cam._FovYRadians        = vFovRad;
    cam._Orthographic       = _Camera.IsOrthographic();
    cam._JitterOffsetPixels = jitterPx;
    cam._BackgroundColor    = _BgState._BackgroundColor;
    cam._Exposure           = _Exposure;
    cam._ToneMapping        = _ToneMapping;
    cam._EnableSkybox       = _BgState._EnableSkybox;
    cam._SkyRotationRadians = MathUtil::ToRadians(_BgState._SkyRotationDeg);
    cam._ShowLights         = _ShowLights;

    _HybridSettings._ResetGiHistory = !_PrevViewProjValid;
    _PrevViewProj      = unjitViewProj;
    _PrevViewProjValid = true;
    _HybridSettings._FrameIndex = _PresentedFrames;

    Render::SkyAtmosphere * activeSky = nullptr;
    if ( _BgState._SkyAtmosphere.IsAtmosphereActive() && _SkyAtmosphere.IsInitialized() )
    {
      _SkyAtmosphere.RecordUpdate(ioGraph, _BgState._SkyAtmosphere, cam._InvViewProj, cam._CameraPos);
      activeSky = &_SkyAtmosphere;
      if ( _BgState._SkyAtmosphere._DriveSunLight )
      {
        const Light sunLight = BuildAtmosphereSunLight(_BgState._SkyAtmosphere, cam._CameraPos.y);
        _GpuScene.SetInjectedSunLight(&sunLight);
      }
      else
      {
        _GpuScene.SetInjectedSunLight(nullptr);
      }
    }
    else
    {
      _SkyAtmosphere.SetInactive();
      _GpuScene.SetInjectedSunLight(nullptr);
    }

    _Deferred.RecordFrame(
      ioGraph,
      _GpuScene,
      cam,
      defRenderW,
      defRenderH,
      ioContext._SwapchainImage,
      &_Accel,
      &_HybridSettings,
      w,
      h,
      useDlss ? &_Dlss : nullptr,
      useDlss ? _DlssMode : DlssMode::Off,
      dlssReset,
      nullptr,
      useDlssRr,
      activeSky,
      nullptr,
      _Particles.IsInitialized() ? &_Particles : nullptr);

    if ( _ScreenshotRequested && !_PendingShotBuf.IsValid() )
    {
      _ScreenshotRequested = false;
      const Gpu::Format scFmt = ioContext._GpuSwapchain->GetFormat();
      Gpu::TextureDesc td;
      td._Width     = w;
      td._Height    = h;
      td._Format    = scFmt;
      td._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::TransferSrc;
      td._DebugName = "ScreenshotTarget";
      Gpu::TextureHandle shotTex = ioContext._GpuDevice->CreateTexture(td);
      if ( shotTex.IsValid() )
      {
        _Deferred.RecordFrame(
          ioGraph,
          _GpuScene,
          cam,
          rw,
          rh,
          shotTex,
          &_Accel,
          &_HybridSettings,
          w,
          h,
          nullptr,
          DlssMode::Off,
          false,
          nullptr,
          false,
          activeSky,
          nullptr,
          _Particles.IsInitialized() ? &_Particles : nullptr);
        scheduleGpuScreenshot(shotTex, scFmt);
      }
    }
  }
  else if ( _ActivePipeline == ActivePipeline::PathTracer )
  {
    const bool dlssRequested = ( _DlssMode != DlssMode::Off ) && ( _Dlss.IsDlssSrSupported() || _Dlss.IsDlssRrSupported() );
    const bool useRr         = dlssRequested && _DlssRayReconstruction && _Dlss.IsDlssRrSupported();
    const bool useDlss       = dlssRequested && ( useRr || _Dlss.IsDlssSrSupported() );

    uint32_t ptRenderW = rw;
    uint32_t ptRenderH = rh;
    Vec2 jitterPx(0.0f);
    if ( useDlss )
    {
      const Render::DlssOptimalSettings opt = _Dlss.QueryOptimalSettings(w, h, _DlssMode, useRr);
      ptRenderW = opt._RenderWidth;
      ptRenderH = opt._RenderHeight;
      jitterPx  = Render::DlssUpscaler::ComputeHaltonJitter(_DlssFrameCounter, ptRenderW, w);
      _LastRenderWidth  = ptRenderW;
      _LastRenderHeight = ptRenderH;
    }

    float zNear = 0.1f;
    float zFar  = 200.0f;
    _Camera.GetZNearFar(zNear, zFar);
    zNear = std::max(0.005f, zNear);
    zFar  = std::max(zNear + 1.0f, zFar);

    Render::PathTracerCameraData ptCam;
    ptCam._CameraPos          = _Camera.GetPos();
    ptCam._CameraForward      = glm::normalize(_Camera.GetForward());
    ptCam._CameraRight        = glm::normalize(_Camera.GetRight());
    ptCam._CameraUp           = glm::normalize(_Camera.GetUp());
    ptCam._FovYDegrees        = glm::degrees(vFovRad);
    ptCam._BackgroundColor    = _BgState._BackgroundColor;
    ptCam._Exposure           = _Exposure;
    ptCam._ToneMapping        = _ToneMapping;
    ptCam._EnableSkybox       = _BgState._EnableSkybox;
    ptCam._SkyRotationRadians = MathUtil::ToRadians(_BgState._SkyRotationDeg);
    ptCam._Orthographic       = _Camera.IsOrthographic();
    ptCam._OrthoHeight        = _Camera.GetOrthographicHeight();

    _PtSettings._ShowLights       = _ShowLights;
    _PtSettings._DlssActive       = useDlss;
    _PtSettings._DlssJitterPixels = jitterPx;
    _PtSettings._CameraNear       = zNear;
    _PtSettings._CameraFar        = zFar;

    if ( useDlss )
    {
      _PathTracer.ResetAccumulation();

      Render::SkyAtmosphere * activeSky = nullptr;
      if ( _BgState._SkyAtmosphere.IsAtmosphereActive() && _SkyAtmosphere.IsInitialized() )
      {
        Mat4x4 skyView(1.0f);
        _Camera.ComputeLookAtMatrix(skyView);
        Mat4x4 skyProj(1.0f);
        const float skyAspect = static_cast<float>(ptRenderW) / static_cast<float>(std::max(1u, ptRenderH));
        if ( _Camera.IsOrthographic() )
        {
          const float halfH = 0.5f * _Camera.GetOrthographicHeight();
          skyProj = glm::orthoRH_ZO(-halfH * skyAspect, halfH * skyAspect, -halfH, halfH, _PtSettings._CameraNear, _PtSettings._CameraFar);
        }
        else
        {
          skyProj = glm::perspectiveRH_ZO(glm::radians(_Camera.GetFOV()), skyAspect, _PtSettings._CameraNear, _PtSettings._CameraFar);
        }
        skyProj[1][1] *= -1.0f; // Vulkan NDC Y-down
        _SkyAtmosphere.RecordUpdate(ioGraph, _BgState._SkyAtmosphere, glm::inverse(skyProj * skyView), ptCam._CameraPos);
        activeSky = &_SkyAtmosphere;
        if ( _BgState._SkyAtmosphere._DriveSunLight )
        {
          const Light sunLight = BuildAtmosphereSunLight(_BgState._SkyAtmosphere, ptCam._CameraPos.y);
          _GpuScene.SetInjectedSunLight(&sunLight);
        }
        else
        {
          _GpuScene.SetInjectedSunLight(nullptr);
        }
      }
      else
      {
        _SkyAtmosphere.SetInactive();
        _GpuScene.SetInjectedSunLight(nullptr);
      }

      _PathTracer.RecordFrame(ioGraph, _GpuScene, _Accel, ptCam, _PtSettings, ptRenderW, ptRenderH, nullptr, activeSky);

      Mat4x4 view(1.0f);
      _Camera.ComputeLookAtMatrix(view);
      Mat4x4 proj(1.0f);
      if ( _Camera.IsOrthographic() )
      {
        const float halfH = _Camera.GetOrthographicHeight() * 0.5f;
        const float halfW = halfH * aspect;
        proj = glm::orthoRH_ZO(-halfW, halfW, -halfH, halfH, zNear, zFar);
      }
      else
      {
        proj = glm::perspectiveRH_ZO(vFovRad, aspect, zNear, zFar);
      }
      proj[1][1] *= -1.0f;

      const Mat4x4 curViewProj  = proj * view;
      const Mat4x4 prevViewProj = _PrevPtViewProjValid ? _PrevPtViewProj : curViewProj;
      const bool dlssReset      = ( _LastDlssMode != _DlssMode ) || ( _LastDlssRr != useRr ) || !_PrevPtViewProjValid;

      _LastDlssMode        = _DlssMode;
      _LastDlssRr          = useRr;
      _PrevPtViewProj      = curViewProj;
      _PrevPtViewProjValid = true;

      const Gpu::TextureHandle dlssOut = _PathTracer.RecordDlssPass(
        ioGraph,
        _Dlss,
        ptCam,
        _DlssMode,
        useRr,
        dlssReset,
        _DlssFrameCounter++,
        jitterPx,
        w,
        h,
        view,
        proj,
        prevViewProj,
        zNear,
        zFar);

      if ( dlssOut.IsValid() )
        _PathTracer.RecordPresentTexture(ioGraph, dlssOut, ioContext._SwapchainImage, w, h, _Exposure, _ToneMapping);
      else
        _PathTracer.RecordPresent(ioGraph, ioContext._SwapchainImage, w, h, _Exposure, _ToneMapping);
    }
    else
    {
      _LastDlssMode        = DlssMode::Off;
      _PrevPtViewProjValid = false;

      Render::SkyAtmosphere * activeSky = nullptr;
      if ( _BgState._SkyAtmosphere.IsAtmosphereActive() && _SkyAtmosphere.IsInitialized() )
      {
        Mat4x4 skyView(1.0f);
        _Camera.ComputeLookAtMatrix(skyView);
        Mat4x4 skyProj(1.0f);
        const float skyAspect = static_cast<float>(rw) / static_cast<float>(std::max(1u, rh));
        if ( _Camera.IsOrthographic() )
        {
          const float halfH = 0.5f * _Camera.GetOrthographicHeight();
          skyProj = glm::orthoRH_ZO(-halfH * skyAspect, halfH * skyAspect, -halfH, halfH, _PtSettings._CameraNear, _PtSettings._CameraFar);
        }
        else
        {
          skyProj = glm::perspectiveRH_ZO(glm::radians(_Camera.GetFOV()), skyAspect, _PtSettings._CameraNear, _PtSettings._CameraFar);
        }
        skyProj[1][1] *= -1.0f; // Vulkan NDC Y-down
        _SkyAtmosphere.RecordUpdate(ioGraph, _BgState._SkyAtmosphere, glm::inverse(skyProj * skyView), ptCam._CameraPos);
        activeSky = &_SkyAtmosphere;
        if ( _BgState._SkyAtmosphere._DriveSunLight )
        {
          const Light sunLight = BuildAtmosphereSunLight(_BgState._SkyAtmosphere, ptCam._CameraPos.y);
          _GpuScene.SetInjectedSunLight(&sunLight);
        }
        else
        {
          _GpuScene.SetInjectedSunLight(nullptr);
        }
        const uint64_t skyVer = _SkyAtmosphere.GetVersion();
        if ( !_LastSkyAtmoActive || ( skyVer != _LastSkyVersion ) )
        {
          _PathTracer.ResetAccumulation();
          _LastSkyVersion    = skyVer;
          _LastSkyAtmoActive = true;
        }
      }
      else
      {
        _SkyAtmosphere.SetInactive();
        _GpuScene.SetInjectedSunLight(nullptr);
        if ( _LastSkyAtmoActive )
        {
          _PathTracer.ResetAccumulation();
          _LastSkyAtmoActive = false;
        }
      }

      if ( !_PathTracer.HasDenoisedFilm() && ( _PathTracer.GetAccumulatedFrames() < _PtMaxSamples ) )
      {
        _PathTracer.RecordFrame(ioGraph, _GpuScene, _Accel, ptCam, _PtSettings, rw, rh, nullptr, activeSky);
      }
      else if ( _PtAutoOidn && !_OidnTriggeredAtCap && !_PathTracer.HasDenoisedFilm() )
      {
        _OidnTriggeredAtCap = true;
        _PathTracer.RunOidnDenoiseOnGpuFilm();
      }

      _PathTracer.RecordPresent(ioGraph, ioContext._SwapchainImage, w, h, _Exposure, _ToneMapping);
    }

    if ( _ScreenshotRequested && !_PendingShotBuf.IsValid() )
    {
      _ScreenshotRequested = false;
      const Gpu::Format scFmt = ioContext._GpuSwapchain->GetFormat();
      Gpu::TextureDesc td;
      td._Width     = w;
      td._Height    = h;
      td._Format    = scFmt;
      td._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::TransferSrc;
      td._DebugName = "ScreenshotTarget";
      Gpu::TextureHandle shotTex = ioContext._GpuDevice->CreateTexture(td);
      if ( shotTex.IsValid() )
      {
        _PathTracer.RecordPresent(ioGraph, shotTex, w, h, _Exposure, _ToneMapping);
        scheduleGpuScreenshot(shotTex, scFmt);
      }
    }
  }
  else // ActivePipeline::SoftwareRasterizer
  {
    EnsureSoftwareRasterizerSynced(rw, rh);
    if ( _SoftRasterizer )
    {
      _SoftRasterizer->Update();
      _SoftRasterizer->RenderToTexture();
      _SoftRasterizer->Done();
      const auto & colorBuf = _SoftRasterizer->GetColorBuffer();
      if ( colorBuf.size() == static_cast<size_t>(rw) * static_cast<size_t>(rh) )
      {
        _SoftBlit.RecordUploadAndBlit(
          ioGraph,
          colorBuf.data(),
          rw,
          rh,
          ioContext._SwapchainImage,
          w,
          h,
          true,
          _Exposure,
          true,
          _ToneMapping);

        if ( _ScreenshotRequested && !_PendingShotBuf.IsValid() )
        {
          _ScreenshotRequested = false;
          const Gpu::Format scFmt = ioContext._GpuSwapchain->GetFormat();
          Gpu::TextureDesc td;
          td._Width     = w;
          td._Height    = h;
          td._Format    = scFmt;
          td._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::TransferSrc;
          td._DebugName = "ScreenshotTarget";
          Gpu::TextureHandle shotTex = ioContext._GpuDevice->CreateTexture(td);
          if ( shotTex.IsValid() )
          {
            _SoftBlit.RecordBlit(ioGraph, shotTex, w, h, true, _Exposure, true, _ToneMapping);
            scheduleGpuScreenshot(shotTex, scFmt);
          }
        }
      }
    }
  }

  // Selection silhouette overlay (always-visible orange outline across all 3 pipelines)
  if ( _OutlineSettings._Enabled && _SelectionOutline.IsInitialized() )
  {
    std::vector<uint32_t> selectedInstances;
    CollectSelectedGpuInstances(selectedInstances);
    if ( !selectedInstances.empty() )
    {
      if ( ( _ActivePipeline == ActivePipeline::SoftwareRasterizer ) && ( _GpuScene.GetActiveSkinJobCount() > 0u ) )
        _GpuScene.RecordSkinningPasses(ioGraph);

      Mat4x4 outlineView(1.0f);
      _Camera.ComputeLookAtMatrix(outlineView);
      float zNear = 0.1f;
      float zFar  = 200.0f;
      _Camera.GetZNearFar(zNear, zFar);
      zNear = std::max(0.005f, zNear);
      zFar  = std::max(zNear + 1.0f, zFar);

      Mat4x4 outlineProj(1.0f);
      if ( _Camera.IsOrthographic() )
      {
        const float halfH = _Camera.GetOrthographicHeight() * 0.5f;
        const float halfW = halfH * aspect;
        outlineProj = glm::orthoRH_ZO(-halfW, halfW, -halfH, halfH, zNear, zFar);
      }
      else
      {
        outlineProj = glm::perspectiveRH_ZO(vFovRad, aspect, zNear, zFar);
      }
      outlineProj[1][1] *= -1.0f; // Vulkan NDC Y-down

      _SelectionOutline.RecordPass(
        ioGraph,
        _GpuScene,
        outlineProj * outlineView,
        selectedInstances,
        ioContext._SwapchainImage,
        w,
        h,
        _OutlineSettings);
    }
  }

  // Non-destructive 3D LOD debug overlay (wire AABBs, frozen reference camera & threshold rings)
  if ( _DebugDraw.IsInitialized() && ( _DebugDraw.SegmentCount() > 0u ) )
  {
    Mat4x4 debugView(1.0f);
    _Camera.ComputeLookAtMatrix(debugView);
    float zNear = 0.1f;
    float zFar  = 200.0f;
    _Camera.GetZNearFar(zNear, zFar);
    zNear = std::max(0.005f, zNear);
    zFar  = std::max(zNear + 1.0f, zFar);

    Mat4x4 debugProj(1.0f);
    if ( _Camera.IsOrthographic() )
    {
      const float halfH = _Camera.GetOrthographicHeight() * 0.5f;
      const float halfW = halfH * aspect;
      debugProj = glm::orthoRH_ZO(-halfW, halfW, -halfH, halfH, zNear, zFar);
    }
    else
    {
      debugProj = glm::perspectiveRH_ZO(vFovRad, aspect, zNear, zFar);
    }
    debugProj[1][1] *= -1.0f; // Vulkan NDC Y-down

    const bool canSampleDepth = ( _ActivePipeline == ActivePipeline::HybridDeferred )
      && ( _Deferred.GetLastRenderWidth() == w )
      && ( _Deferred.GetLastRenderHeight() == h );
    const Gpu::TextureHandle depthTex = canSampleDepth
      ? _Deferred.GetLastDepthTexture()
      : Gpu::TextureHandle::Invalid();

    _DebugDraw.RecordPass(ioGraph, debugProj * debugView, ioContext._SwapchainImage, w, h, depthTex, true);
  }

  ++_PresentedFrames;
  if ( ( _SmokeFrameLimit > 0u ) && ( _PresentedFrames >= _SmokeFrameLimit ) )
    ioContext._ShouldQuit = true;
}

} // namespace RTRT
