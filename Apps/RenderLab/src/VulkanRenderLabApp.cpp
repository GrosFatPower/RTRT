#include "VulkanRenderLabApp.h"

#include <RTRT/Assets/Loader.h>
#include <RTRT/Gpu/Device.h>
#include <RTRT/Gpu/Swapchain.h>

#include "NativeFileDialog.h"
#include "PathUtils.h"
#include "Util.h"

#include "imgui.h"
#include "ImGuizmo.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>

namespace RTRT
{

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

  if ( !_GpuScene.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &err) )
  {
    std::cerr << "VulkanRenderLabApp: GpuScene::Initialize failed: " << err << std::endl;
    return 1;
  }

  if ( !_Accel.Initialize(*ioContext._GpuDevice, &err) )
  {
    std::cerr << "VulkanRenderLabApp: GpuAccelStruct::Initialize failed: " << err << std::endl;
    return 1;
  }

  if ( !_Deferred.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &err, swapchainFmt) )
  {
    std::cerr << "VulkanRenderLabApp: DeferredPipeline::Initialize failed: " << err << std::endl;
    return 1;
  }

  if ( !_PathTracer.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &err, swapchainFmt) )
  {
    std::cerr << "VulkanRenderLabApp: PathTracerPipeline::Initialize failed: " << err << std::endl;
    return 1;
  }

  _HybridSettings._EnableRtShadows       = true;
  _HybridSettings._EnableRtGiReflections = true;
  _HybridSettings._EnableDenoiser        = true;
  _HybridSettings._RtBackend             = Render::RayTraceBackend::Auto;

  _PtSettings._Backend         = Render::RayTraceBackend::Auto;
  _PtSettings._MaxBounces      = 4u;
  _PtSettings._SamplesPerFrame = 1u;

  if ( ioContext._Window )
  {
    glfwSetWindowUserPointer(ioContext._Window.get(), this);
    glfwSetDropCallback(ioContext._Window.get(), &VulkanRenderLabApp::DropCallback);
  }

  DiscoverScenes();

  std::string startupScene = _InitialScenePath;
  if ( startupScene.empty() && ( _CurrentSceneIdx >= 0 ) && ( _CurrentSceneIdx < static_cast<int>(_SceneFiles.size()) ) )
    startupScene = _SceneFiles[static_cast<size_t>(_CurrentSceneIdx)];

  if ( !startupScene.empty() )
    LoadSceneByPath(startupScene);

  return 0;
}

void VulkanRenderLabApp::OnShutdown( Framework::AppContext & ioContext )
{
  if ( ioContext._Window )
    glfwSetDropCallback(ioContext._Window.get(), nullptr);

  _PathTracer.Shutdown();
  _Deferred.Shutdown();
  _Accel.Shutdown();
  _GpuScene.Shutdown();
  _World.Clear();
  _Assets.Clear();
}

// ----------------------------------------------------------------------------
// Scene Discovery & Loading
// ----------------------------------------------------------------------------

void VulkanRenderLabApp::DiscoverScenes()
{
  _SceneFiles.clear();
  _SceneNames.clear();
  _CurrentSceneIdx = -1;

  std::vector<std::string> rawNames;
  Util::RetrieveSceneFiles(PathUtils::GetAssetPath(""), _SceneFiles, &rawNames);

  for ( size_t i = 0; i < rawNames.size(); ++i )
  {
    _SceneNames.push_back(rawNames[i]);
    if ( rawNames[i] == "TexturedBox.scene" )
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

  if ( _GpuScene.IsInitialized() )
    _GpuScene.ClearScene();

  _World.Clear();
  _Assets.Clear();
  _Extractor.ResetLegacyMapping();

  RenderSettings loadedSettings;
  if ( !Assets::Loader::LoadScene(resolvedPath, _World, _Assets, loadedSettings) )
  {
    _StatusMessage = "Failed to load scene: " + resolvedPath;
    std::cerr << "VulkanRenderLabApp: " << _StatusMessage << std::endl;
    return false;
  }

  _LegacyLoadSettings = loadedSettings;
  _Exposure           = ( loadedSettings._Exposure > 0.0f ) ? loadedSettings._Exposure : 1.0f;
  _ToneMapping        = loadedSettings._ToneMapping;
  _BackgroundColor    = loadedSettings._BackgroundColor;
  _CurrentScenePath   = resolvedPath;

  SyncLoadedCameraAndLights();

  _World.UpdateTransformHierarchy();
  _World.SnapshotPreviousTransforms();

  Render::FramePacket pkt;
  _Extractor.Extract(_World, _Assets, pkt);

  // Full GpuScene + GpuAccelStruct upload (defer CPU Compute BVH when HW RT is active)
  _GpuScene.SyncFromFramePacket(pkt, _Assets, &_World);
  _Accel.Build(_GpuScene, nullptr, true);

  _NeedFullAccelBuild = false;
  _NeedTlasUpdate     = false;
  _StatusMessage      = "Loaded: " + std::filesystem::path(resolvedPath).filename().string();
  return true;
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

  const Vec3 sceneCenter = hasBounds ? (0.5f * (bMin + bMax)) : Vec3(0.0f);
  const float sceneRadius = hasBounds ? std::max(0.5f, glm::length(bMax - bMin) * 0.5f) : 3.0f;
  _MoveSpeed = std::max(0.5f, sceneRadius * 0.75f);

  // Use imported active camera if present, else auto-frame scene bounds.
  // Note: RTRT::Camera::Initialize takes horizontal FOV in DEGREES (not radians).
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
    }
  }
  else
  {
    const Vec3 eye = sceneCenter + Vec3(0.0f, sceneRadius * 0.4f, sceneRadius * 2.2f);
    _Camera.SetCameraMode(CameraMode::Orbit);
    _Camera.Initialize(eye, sceneCenter, 60.0f);
    _Camera.SetProjection(CameraProjection::Perspective);
    _Camera.SetZNearFar(std::max(0.01f, sceneRadius * 0.01f), std::max(100.0f, sceneRadius * 20.0f));
  }

  // Seed a default key light if an unlit .obj / .gltf was opened directly
  if ( _World.Lights().Empty() )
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
  const bool lmbDown = !io.WantCaptureMouse && !ImGuizmo::IsUsing() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
  const bool altDown = ( glfwGetKey(win, GLFW_KEY_LEFT_ALT) == GLFW_PRESS ) ||
                       ( glfwGetKey(win, GLFW_KEY_RIGHT_ALT) == GLFW_PRESS );

  if ( !mmbDown )
  {
    _MiddleLeftWasDown = false;
    _MiddleZoomLatch   = false;
  }

  // Match RenderLab (Test5) camera modes:
  // - Right mouse held: FreeLook in-place look + WASD/EQ fly
  // - Otherwise: Orbit around pivot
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
        // Note: Camera::Strafe internally computes (_Right * -iDx + _Up * iDy)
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
      const float wheel = _InvertScrollZoom ? -io.MouseWheel : io.MouseWheel;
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
    const float step  = _MoveSpeed * boost * iDeltaTime;

    if ( rmbDown )
    {
      // FreeLook fly movement while Right Mouse Button is held
      if ( glfwGetKey(win, GLFW_KEY_W) == GLFW_PRESS ) { _Camera.Walk( step);       camMoved = true; }
      if ( glfwGetKey(win, GLFW_KEY_S) == GLFW_PRESS ) { _Camera.Walk(-step);       camMoved = true; }
      if ( glfwGetKey(win, GLFW_KEY_A) == GLFW_PRESS ) { _Camera.Strafe( step, 0);  camMoved = true; }
      if ( glfwGetKey(win, GLFW_KEY_D) == GLFW_PRESS ) { _Camera.Strafe(-step, 0);  camMoved = true; }
      if ( glfwGetKey(win, GLFW_KEY_E) == GLFW_PRESS ) { _Camera.Strafe(0,  step);  camMoved = true; }
      if ( glfwGetKey(win, GLFW_KEY_Q) == GLFW_PRESS ) { _Camera.Strafe(0, -step);  camMoved = true; }
    }
    else
    {
      // Orbit mode keyboard controls (matching Test5)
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

void VulkanRenderLabApp::OnUpdate( Framework::AppContext & ioContext, float iDeltaTime )
{
  if ( !_PendingDroppedFiles.empty() )
  {
    const std::string path = _PendingDroppedFiles.back();
    _PendingDroppedFiles.clear();
    LoadSceneByPath(path);
  }

  ProcessCameraInput(ioContext, iDeltaTime);

  _World.SnapshotPreviousTransforms();
  _World.UpdateAnimations(iDeltaTime, _Assets);
  _World.UpdateTransformHierarchy();
  _World.UpdateSkinning(_Assets);

  Render::FramePacket pkt;
  _Extractor.Extract(_World, _Assets, pkt);

  const bool geomChanged = pkt.HasGeometryOrInstanceChanges();
  const bool matChanged  = pkt.HasMaterialOrTextureChanges();

  if ( geomChanged || matChanged || pkt._LightsDirty )
  {
    _GpuScene.SyncFromFramePacket(pkt, _Assets, &_World);
    if ( !pkt._DirtyMeshes.empty() || _NeedFullAccelBuild )
    {
      _Accel.Build(_GpuScene, nullptr, true);
      _NeedFullAccelBuild = false;
      _NeedTlasUpdate     = false;
    }
    else if ( geomChanged || _NeedTlasUpdate )
    {
      _Accel.UpdateTlas(_GpuScene);
      _NeedTlasUpdate = false;
    }

    _PathTracer.ResetAccumulation();
    _OidnTriggeredAtCap = false;
  }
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
      ImGui::EndMenu();
    }
    if ( ImGui::BeginMenu("Panels") )
    {
      ImGui::MenuItem("Vulkan Workbench", nullptr, &_ShowWorkbenchPanel);
      ImGui::MenuItem("Scene Hierarchy & Inspector", nullptr, &_ShowEditorPanels);
      ImGui::EndMenu();
    }

    ImGui::Separator();
    const Gpu::DeviceFeatures & feat = ioContext._GpuDevice->GetFeatures();
    ImGui::TextDisabled("Vulkan %u.%u | %s | %.1f FPS",
      feat._ApiVersionMajor,
      feat._ApiVersionMinor,
      feat._DeviceName.c_str(),
      ImGui::GetIO().Framerate);

    ImGui::EndMainMenuBar();
  }

  if ( _ShowWorkbenchPanel )
  {
    ImGui::SetNextWindowPos(ImVec2(12.0f, 32.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(370.0f, 520.0f), ImGuiCond_FirstUseEver);
    if ( ImGui::Begin("RenderLab — Vulkan 1.3 Workbench", &_ShowWorkbenchPanel) )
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
      ImGui::TextDisabled("%u meshes | %u inst | %u lights",
        _GpuScene.GetMeshCount(),
        _GpuScene.GetInstanceCount(),
        _GpuScene.GetLightCount());

      if ( !_StatusMessage.empty() )
        ImGui::TextWrapped("%s", _StatusMessage.c_str());

      ImGui::Separator();

      // Pipeline selector (zero scene reload!)
      int mode = static_cast<int>(_ActivePipeline);
      if ( ImGui::RadioButton("Hybrid RT Deferred", mode == 0) )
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

      ImGui::Separator();

      // Shared Display & Camera settings
      if ( ImGui::SliderFloat("Exposure", &_Exposure, 0.05f, 8.0f, "%.2f") )
      {
      }
      ImGui::Checkbox("ACES Tone Mapping", &_ToneMapping);
      if ( ImGui::ColorEdit3("Sky / Background", &_BackgroundColor.x) )
      {
        _PathTracer.ResetAccumulation();
        _OidnTriggeredAtCap = false;
      }
      ImGui::SliderFloat("Camera Speed", &_MoveSpeed, 0.2f, 50.0f, "%.1f");
      float fovDeg = _Camera.GetFOVInDegrees();
      if ( ImGui::SliderFloat("Horizontal FOV", &fovDeg, 15.0f, 120.0f, "%.1f deg") )
      {
        _Camera.SetFOVInDegrees(fovDeg);
        _PathTracer.ResetAccumulation();
        _OidnTriggeredAtCap = false;
      }
      ImGui::Checkbox("Invert Scroll Zoom", &_InvertScrollZoom);
      if ( ImGui::TreeNode("Camera Controls") )
      {
        ImGui::BulletText("Right mouse: free-look rotation (+ W/A/S/D/E/Q fly)");
        ImGui::BulletText("Middle mouse: pan | Middle+Left or Alt+Left: orbit");
        ImGui::BulletText("Mouse wheel or W/S: zoom | A/D: orbit yaw");
        ImGui::TreePop();
      }

      ImGui::Separator();

      const char * backendItems[] = { "Auto (Prefer HW RayQuery)", "Hardware VK_KHR_ray_query", "Compute Shader BVH" };

      if ( _ActivePipeline == ActivePipeline::HybridDeferred )
      {
        ImGui::Text("Hybrid RT Deferred Settings");
        ImGui::Checkbox("RT Shadows", &_HybridSettings._EnableRtShadows);
        ImGui::Checkbox("RT Specular Reflections", &_HybridSettings._EnableRtGiReflections);
        ImGui::Checkbox("Edge-Stopping Denoiser (NRD)", &_HybridSettings._EnableDenoiser);

        int rtBackend = static_cast<int>(_HybridSettings._RtBackend);
        if ( ImGui::Combo("RT Backend", &rtBackend, backendItems, 3) )
          _HybridSettings._RtBackend = static_cast<Render::RayTraceBackend>(rtBackend);

        ImGui::Separator();
        ImGui::Text("GPU Pass Timings:");
        for ( const Gpu::PassTiming & pt : _Deferred.GetLastPassTimings() )
          ImGui::BulletText("%s: %.3f ms", pt._Name.c_str(), pt._GpuMilliseconds);
      }
      else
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
    }
    ImGui::End();
  }

  // Reusable SceneEditor panels + 3D viewport ImGuizmo
  if ( _ShowEditorPanels )
  {
    const Framework::SceneEditorResult edRes = _SceneEditor.DrawPanels(_World, _Assets);
    if ( edRes._WorldLoaded )
    {
      SyncLoadedCameraAndLights();
      _NeedFullAccelBuild = true;
      _PathTracer.ResetAccumulation();
    }
    else if ( edRes._WorldModified || edRes._AssetsModified )
    {
      _NeedTlasUpdate = true;
      _PathTracer.ResetAccumulation();
    }

    const float aspect = ( ioContext._Height > 0 )
      ? ( static_cast<float>(ioContext._Width) / static_cast<float>(ioContext._Height) )
      : 1.0f;
    Mat4x4 view(1.0f);
    Mat4x4 proj(1.0f);
    _Camera.ComputeLookAtMatrix(view);
    _Camera.ComputeProjMatrix(aspect, proj);

    if ( _SceneEditor.DrawGizmo(
      _World,
      view,
      proj,
      Vec2(0.0f, 0.0f),
      Vec2(static_cast<float>(ioContext._Width), static_cast<float>(ioContext._Height))) )
    {
      _NeedTlasUpdate = true;
      _PathTracer.ResetAccumulation();
      _OidnTriggeredAtCap = false;
    }
  }
}

// ----------------------------------------------------------------------------
// Vulkan 1.3 Frame Recording
// ----------------------------------------------------------------------------

void VulkanRenderLabApp::OnRenderVulkan( Framework::AppContext & ioContext, Gpu::RenderGraph & ioGraph )
{
  const uint32_t w = static_cast<uint32_t>(std::max(1, ioContext._Width));
  const uint32_t h = static_cast<uint32_t>(std::max(1, ioContext._Height));
  const float aspect = static_cast<float>(w) / static_cast<float>(h);

  // RTRT::Camera::_FOV is horizontal FOV in radians; convert to vertical FOV for projection & raygen
  const float hFovRad = _Camera.GetFOV();
  const float vFovRad = ( aspect > 1.0f )
    ? ( 2.0f * std::atan(std::tan(hFovRad * 0.5f) / aspect) )
    : ( 2.0f * std::atan(std::tan(hFovRad * 0.5f) * aspect) );

  if ( _ActivePipeline == ActivePipeline::HybridDeferred )
  {
    Mat4x4 view(1.0f);
    _Camera.ComputeLookAtMatrix(view);
    float zNear = 0.1f;
    float zFar  = 200.0f;
    _Camera.GetZNearFar(zNear, zFar);

    Mat4x4 proj(1.0f);
    if ( _Camera.IsOrthographic() )
    {
      const float halfH = _Camera.GetOrthographicHeight() * 0.5f;
      const float halfW = halfH * aspect;
      proj = glm::orthoRH_ZO(-halfW, halfW, -halfH, halfH, std::max(0.005f, zNear), std::max(1.0f, zFar));
    }
    else
    {
      proj = glm::perspectiveRH_ZO(vFovRad, aspect, std::max(0.005f, zNear), std::max(1.0f, zFar));
    }
    proj[1][1] *= -1.0f; // Vulkan NDC Y-down

    const Mat4x4 viewProj = proj * view;

    Render::DeferredCameraData cam;
    cam._ViewProj           = viewProj;
    cam._InvViewProj        = glm::inverse(viewProj);
    cam._PrevViewProj       = _PrevViewProjValid ? _PrevViewProj : viewProj;
    cam._CameraPos          = _Camera.GetPos();
    cam._Near               = zNear;
    cam._Far                = zFar;
    cam._BackgroundColor    = _BackgroundColor;
    cam._Exposure           = _Exposure;
    cam._ToneMapping        = _ToneMapping;
    cam._EnableSkybox       = _LegacyLoadSettings._EnableSkybox && _LegacyLoadSettings._EnableBackGround;
    cam._SkyRotationRadians = MathUtil::ToRadians(_LegacyLoadSettings._SkyBoxRotation);

    _PrevViewProj      = viewProj;
    _PrevViewProjValid = true;
    _HybridSettings._FrameIndex = _PresentedFrames;

    _Deferred.RecordFrame(
      ioGraph,
      _GpuScene,
      cam,
      w,
      h,
      ioContext._SwapchainImage,
      &_Accel,
      &_HybridSettings);
  }
  else
  {
    Render::PathTracerCameraData ptCam;
    ptCam._CameraPos          = _Camera.GetPos();
    ptCam._CameraForward      = glm::normalize(_Camera.GetForward());
    ptCam._CameraRight        = glm::normalize(_Camera.GetRight());
    ptCam._CameraUp           = glm::normalize(_Camera.GetUp());
    ptCam._FovYDegrees        = glm::degrees(vFovRad);
    ptCam._BackgroundColor    = _BackgroundColor;
    ptCam._Exposure           = _Exposure;
    ptCam._ToneMapping        = _ToneMapping;
    ptCam._EnableSkybox       = _LegacyLoadSettings._EnableSkybox && _LegacyLoadSettings._EnableBackGround;
    ptCam._SkyRotationRadians = MathUtil::ToRadians(_LegacyLoadSettings._SkyBoxRotation);

    if ( !_PathTracer.HasDenoisedFilm() && ( _PathTracer.GetAccumulatedFrames() < _PtMaxSamples ) )
    {
      _PathTracer.RecordFrame(ioGraph, _GpuScene, _Accel, ptCam, _PtSettings, w, h);
    }
    else if ( _PtAutoOidn && !_OidnTriggeredAtCap && !_PathTracer.HasDenoisedFilm() )
    {
      _OidnTriggeredAtCap = true;
      _PathTracer.RunOidnDenoiseOnGpuFilm();
    }

    _PathTracer.RecordPresent(ioGraph, ioContext._SwapchainImage, w, h, _Exposure, _ToneMapping);
  }

  ++_PresentedFrames;
  if ( ( _SmokeFrameLimit > 0u ) && ( _PresentedFrames >= _SmokeFrameLimit ) )
    ioContext._ShouldQuit = true;
}

} // namespace RTRT
