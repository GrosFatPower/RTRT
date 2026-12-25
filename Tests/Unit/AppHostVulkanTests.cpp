#include "Unit/AppHostVulkanTests.h"

#include "RTRT/Assets/Registry.h"
#include "RTRT/Framework/App/AppHost.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/Swapchain.h"
#include "RTRT/Render/DeferredPipeline.h"
#include "RTRT/Render/Extractor.h"
#include "RTRT/Render/GpuAccelStruct.h"
#include "RTRT/Render/GpuScene.h"
#include "RTRT/World/EntityWorld.h"

#include "imgui.h"

#include <iostream>
#include <string>

namespace RTRT
{
namespace Tests
{

namespace
{

class SmokeVulkanApp final : public Framework::IApplication
{
public:

  uint32_t _PresentedFrames = 0u;
  uint32_t _UiFrames        = 0u;
  bool     _InitOk          = false;

  int OnInit( Framework::AppContext & ioContext ) override
  {
    if ( !ioContext._GpuDevice || !ioContext._GpuSwapchain || !ioContext._SlangCompiler )
      return 1;

    std::string err;
    if ( !_GpuScene.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &err)
      || !_Accel.Initialize(*ioContext._GpuDevice, &err)
      || !_Deferred.Initialize(*ioContext._GpuDevice, ioContext._SlangCompiler, &err, ioContext._GpuSwapchain->GetFormat()) )
    {
      std::cerr << "SmokeVulkanApp::OnInit failed: " << err << std::endl;
      return 1;
    }

    Assets::Mesh quad;
    quad._Name = "Quad";
    quad._Vertices = {
      Vec3(-0.8f, -0.8f, 0.0f),
      Vec3( 0.8f, -0.8f, 0.0f),
      Vec3( 0.8f,  0.8f, 0.0f),
      Vec3(-0.8f,  0.8f, 0.0f)
    };
    quad._Normals = { Vec3(0, 0, 1), Vec3(0, 0, 1), Vec3(0, 0, 1), Vec3(0, 0, 1) };
    quad._UVs     = { Vec2(0, 0), Vec2(1, 0), Vec2(1, 1), Vec2(0, 1) };
    quad._Indices = {
      Vec3i(0, 0, 0), Vec3i(1, 1, 1), Vec3i(2, 2, 2),
      Vec3i(0, 0, 0), Vec3i(2, 2, 2), Vec3i(3, 3, 3)
    };
    quad.ComputeBounds();
    const Core::MeshHandle meshH = _Assets.AddMesh(std::move(quad), "smoke_quad");

    Assets::Material mat;
    mat._Name   = "BluePBR";
    mat._Albedo = Vec3(0.2f, 0.5f, 0.9f);
    const Core::MaterialHandle matH = _Assets.AddMaterial(std::move(mat), "smoke_mat");

    Core::EntityHandle e = _World.CreateEntity("Quad");
    World::RenderableComponent r;
    r._Mesh     = meshH;
    r._Material = matH;
    _World.AddRenderable(e, r);

    Core::EntityHandle light = _World.CreateEntity("Light");
    _World.GetTransform(light)->_LocalPos = Vec3(0.0f, 1.0f, 2.5f);
    _World.MarkTransformDirty(light);
    World::LightComponent lc;
    lc._Emission  = Vec3(20.0f, 20.0f, 20.0f);
    lc._Intensity = 1.0f;
    _World.AddLight(light, lc);

    _World.UpdateTransformHierarchy();
    _World.SnapshotPreviousTransforms();

    Render::FramePacket pkt;
    _Extractor.Extract(_World, _Assets, pkt);
    if ( !_GpuScene.SyncFromFramePacket(pkt, _Assets, &_World) || !_Accel.Build(_GpuScene) )
      return 1;

    _InitOk = true;
    return 0;
  }

  void OnRenderUI( Framework::AppContext & ioContext ) override
  {
    (void)ioContext;
    ImGui::Begin("Vulkan AppHost Smoke Overlay");
    ImGui::Text("Vulkan 1.3 + Swapchain + ImGui Frame %u", _UiFrames);
    ImGui::Button("Test Button");
    ImGui::End();
    ++_UiFrames;
  }

  void OnRenderVulkan( Framework::AppContext & ioContext, Gpu::RenderGraph & ioGraph ) override
  {
    const float aspect = ( ioContext._Height > 0 )
      ? ( static_cast<float>(ioContext._Width) / static_cast<float>(ioContext._Height) )
      : 1.0f;
    const Vec3 camPos(0.0f, 0.0f, 2.5f);
    const Mat4x4 view = glm::lookAt(camPos, Vec3(0.0f), Vec3(0.0f, 1.0f, 0.0f));
    Mat4x4 proj = glm::perspectiveRH_ZO(glm::radians(60.0f), aspect, 0.1f, 50.0f);
    proj[1][1] *= -1.0f;

    Render::DeferredCameraData cam;
    cam._ViewProj    = proj * view;
    cam._InvViewProj = glm::inverse(cam._ViewProj);
    cam._PrevViewProj = cam._ViewProj;
    cam._CameraPos   = camPos;

    Render::DeferredHybridSettings hybrid;
    hybrid._EnableRtShadows = true;
    hybrid._EnableDenoiser  = true;
    hybrid._FrameIndex      = _PresentedFrames;

    _Deferred.RecordFrame(
      ioGraph,
      _GpuScene,
      cam,
      static_cast<uint32_t>(ioContext._Width),
      static_cast<uint32_t>(ioContext._Height),
      ioContext._SwapchainImage,
      &_Accel,
      &hybrid);

    ++_PresentedFrames;
    if ( _PresentedFrames >= 3u )
      ioContext._ShouldQuit = true;
  }

  void OnShutdown( Framework::AppContext & ioContext ) override
  {
    (void)ioContext;
    _Deferred.Shutdown();
    _Accel.Shutdown();
    _GpuScene.Shutdown();
  }

private:

  Assets::Registry         _Assets;
  World::EntityWorld       _World;
  Render::Extractor        _Extractor;
  Render::GpuScene         _GpuScene;
  Render::GpuAccelStruct   _Accel;
  Render::DeferredPipeline _Deferred;
};

} // namespace

// ----------------------------------------------------------------------------
// TestAppHostVulkanWindowAndImGuiLoop
// ----------------------------------------------------------------------------

bool TestAppHostVulkanWindowAndImGuiLoop()
{
  Framework::AppHostConfig cfg;
  cfg._Title               = "RTRT_VulkanAppHostTest";
  cfg._Width               = 320;
  cfg._Height              = 240;
  cfg._VSync               = false;
  cfg._Visible             = false;
  cfg._ManageImGuiInVulkan = true;
  cfg._GraphicsApi         = Framework::GraphicsApi::Vulkan13;

  Framework::AppHost host(cfg);
  SmokeVulkanApp app;
  const int rc = host.Run(app);
  if ( ( rc != 0 ) || !app._InitOk || ( app._PresentedFrames < 3u ) || ( app._UiFrames < 3u ) )
  {
    std::cerr << "Unit test failed: AppHost Vulkan13 + ImGui loop failed (rc=" << rc
              << ", initOk=" << app._InitOk
              << ", presented=" << app._PresentedFrames
              << ", ui=" << app._UiFrames << ")" << std::endl;
    return false;
  }

  return true;
}

} // namespace Tests
} // namespace RTRT
