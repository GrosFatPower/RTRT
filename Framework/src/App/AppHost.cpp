#include <RTRT/Framework/App/AppHost.h>

#include <RTRT/Gpu/CommandList.h>
#include <RTRT/Gpu/Device.h>
#include <RTRT/Gpu/RenderGraph.h>
#include <RTRT/Gpu/SlangCompiler.h>
#include <RTRT/Gpu/Swapchain.h>

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
#include <volk.h>
#endif
#include <GLFW/glfw3.h>

#include "imgui.h"
#include "backends/imgui_impl_glfw.h"
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
#define IMGUI_IMPL_VULKAN_USE_VOLK
#include "backends/imgui_impl_vulkan.h"
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
#include "App/AppHostMetalBridge.h"
#endif

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <vector>

namespace RTRT::Framework
{

namespace
{

void GlfwErrorCallback( int iError, const char * iDescription )
{
  std::cerr << "GLFW Error " << iError << ": " << ( iDescription ? iDescription : "" ) << std::endl;
}

} // namespace

// ----------------------------------------------------------------------------
// CTOR / DTOR
// ----------------------------------------------------------------------------
AppHost::AppHost( const AppHostConfig & iConfig )
  : _Config(iConfig)
{
}

AppHost::~AppHost()
{
  ShutdownWindowAndContext();
}

// ----------------------------------------------------------------------------
// InitializeWindowAndContext
// ----------------------------------------------------------------------------
bool AppHost::InitializeWindowAndContext()
{
  glfwSetErrorCallback(GlfwErrorCallback);
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( volkInitialize() == VK_SUCCESS )
    glfwInitVulkanLoader(vkGetInstanceProcAddr);
#endif
  if ( !glfwInit() )
  {
    std::cerr << "AppHost : Failed to initialize GLFW!" << std::endl;
    return false;
  }
  _GlfwInitialized = true;

  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  glfwWindowHint(GLFW_VISIBLE, _Config._Visible ? GLFW_TRUE : GLFW_FALSE);

  GLFWwindow * rawWindow = glfwCreateWindow(_Config._Width, _Config._Height, _Config._Title.c_str(), nullptr, nullptr);
  if ( !rawWindow )
  {
    std::cerr << "AppHost : Failed to create GLFW window!" << std::endl;
    ShutdownWindowAndContext();
    return false;
  }

  _Context._Window = std::shared_ptr<GLFWwindow>(rawWindow, []( GLFWwindow * iWindow )
  {
    if ( iWindow )
      glfwDestroyWindow(iWindow);
  });
  _Context._Width      = _Config._Width;
  _Context._Height     = _Config._Height;
  _Context._ShouldQuit = false;

  if ( !InitializeVulkanBackend() )
  {
    ShutdownWindowAndContext();
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// Vulkan 1.3 + Swapchain + imgui_impl_vulkan Initialization
// ----------------------------------------------------------------------------
bool AppHost::InitializeVulkanBackend()
{
#if ( defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN ) || ( defined(RTRT_HAS_METAL) && RTRT_HAS_METAL )
  Gpu::DeviceCreateInfo devCI;
  devCI._AppName    = _Config._Title;
  devCI._Headless   = false;
  devCI._EnableDlss = true;

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  uint32_t glfwExtCount = 0;
  const char ** glfwExts = glfwGetRequiredInstanceExtensions(&glfwExtCount);
  for ( uint32_t i = 0; i < glfwExtCount; ++i )
    devCI._InstanceExtensions.push_back(glfwExts[i]);
#endif

  _GpuDevice     = std::make_unique<Gpu::Device>();
  _SlangCompiler = std::make_unique<Gpu::SlangCompiler>();
  _GpuSwapchain  = std::make_unique<Gpu::Swapchain>();
  _RenderGraph   = std::make_unique<Gpu::RenderGraph>();

  std::string err;
  if ( !_GpuDevice->Initialize(devCI, &err) )
  {
    std::cerr << "AppHost : GPU Device::Initialize failed: " << err << std::endl;
    return false;
  }

  if ( Gpu::SlangCompiler::IsAvailable() )
    _SlangCompiler->Initialize();

  int fbW = _Config._Width;
  int fbH = _Config._Height;
  glfwGetFramebufferSize(_Context._Window.get(), &fbW, &fbH);
  fbW = std::max(1, fbW);
  fbH = std::max(1, fbH);

  if ( !_GpuSwapchain->Initialize(*_GpuDevice, _Context._Window.get(), static_cast<uint32_t>(fbW), static_cast<uint32_t>(fbH), _Config._VSync, &err) )
  {
    std::cerr << "AppHost : GPU Swapchain::Initialize failed: " << err << std::endl;
    return false;
  }

  _Context._GpuDevice     = _GpuDevice.get();
  _Context._GpuSwapchain  = _GpuSwapchain.get();
  _Context._SlangCompiler = _SlangCompiler.get();
  _Context._Width         = static_cast<int>(_GpuSwapchain->GetWidth());
  _Context._Height        = static_cast<int>(_GpuSwapchain->GetHeight());

  if ( _Config._ManageImGuiInVulkan )
  {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO & io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    ImGui::StyleColorsDark();

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
    ImGui_ImplGlfw_InitForVulkan(_Context._Window.get(), true);

    const Gpu::VulkanNativeHandles nh = _GpuDevice->GetNativeHandles();
    _SwapchainVkColorFormat = _GpuSwapchain->GetNativeVkFormat();
    const VkFormat * colorFormatPtr = reinterpret_cast<const VkFormat *>(&_SwapchainVkColorFormat);

    VkPipelineRenderingCreateInfoKHR pipeRenderingCI = {};
    pipeRenderingCI.sType                   = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR;
    pipeRenderingCI.colorAttachmentCount    = 1;
    pipeRenderingCI.pColorAttachmentFormats = colorFormatPtr;

    ImGui_ImplVulkan_InitInfo initInfo = {};
    initInfo.ApiVersion         = VK_API_VERSION_1_3;
    initInfo.Instance           = static_cast<VkInstance>(nh._Instance);
    initInfo.PhysicalDevice     = static_cast<VkPhysicalDevice>(nh._PhysicalDevice);
    initInfo.Device             = static_cast<VkDevice>(nh._Device);
    initInfo.QueueFamily        = nh._GraphicsQueueFamily;
    initInfo.Queue              = static_cast<VkQueue>(nh._GraphicsQueue);
    initInfo.DescriptorPoolSize = 128;
    initInfo.MinImageCount      = std::max(2u, _GpuSwapchain->GetImageCount());
    initInfo.ImageCount         = std::max(2u, _GpuSwapchain->GetImageCount());
    initInfo.UseDynamicRendering = true;
    initInfo.PipelineInfoMain.PipelineRenderingCreateInfo = pipeRenderingCI;
    initInfo.PipelineInfoMain.MSAASamples                 = VK_SAMPLE_COUNT_1_BIT;

    if ( !ImGui_ImplVulkan_Init(&initInfo) )
    {
      std::cerr << "AppHost : ImGui_ImplVulkan_Init failed!" << std::endl;
      ImGui_ImplGlfw_Shutdown();
      ImGui::DestroyContext();
      return false;
    }
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
    ImGui_ImplGlfw_InitForOther(_Context._Window.get(), true);
    _SwapchainVkColorFormat = _GpuSwapchain->GetNativePixelFormat();
    const Gpu::GpuNativeHandles nh = _GpuDevice->GetGpuNativeHandles();
    if ( !AppHostMetal_InitImGui(nh._Device) )
    {
      std::cerr << "AppHost : ImGui_ImplMetal_Init failed!" << std::endl;
      ImGui_ImplGlfw_Shutdown();
      ImGui::DestroyContext();
      return false;
    }
#endif

    _ImGuiVulkanInitialized = true;
  }

  return true;
#else
  std::cerr << "AppHost : No GPU backend compiled into RTRT!" << std::endl;
  return false;
#endif
}

void AppHost::ShutdownVulkanBackend()
{
#if ( defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN ) || ( defined(RTRT_HAS_METAL) && RTRT_HAS_METAL )
  if ( _GpuDevice && _GpuDevice->IsInitialized() )
    _GpuDevice->WaitIdle();

  if ( _RenderGraph && _GpuDevice && _GpuDevice->IsInitialized() )
    _RenderGraph->DestroyTransientResources(*_GpuDevice);

  if ( _ImGuiVulkanInitialized )
  {
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
    ImGui_ImplVulkan_Shutdown();
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
    AppHostMetal_ShutdownImGui();
#endif
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    _ImGuiVulkanInitialized = false;
  }

  if ( _GpuSwapchain )
    _GpuSwapchain->Shutdown();
  if ( _SlangCompiler )
    _SlangCompiler->Shutdown();
  if ( _GpuDevice )
    _GpuDevice->Shutdown();
#endif

  _RenderGraph.reset();
  _GpuSwapchain.reset();
  _SlangCompiler.reset();
  _GpuDevice.reset();

  _Context._GpuDevice     = nullptr;
  _Context._GpuSwapchain  = nullptr;
  _Context._SlangCompiler = nullptr;
  _Context._SwapchainImage = Gpu::TextureHandle::Invalid();
}

// ----------------------------------------------------------------------------
// ShutdownWindowAndContext
// ----------------------------------------------------------------------------
void AppHost::ShutdownWindowAndContext()
{
  ShutdownVulkanBackend();

  _Context._Window.reset();
  if ( _GlfwInitialized )
  {
    glfwTerminate();
    _GlfwInitialized = false;
  }
}

// ----------------------------------------------------------------------------
// Run
// ----------------------------------------------------------------------------
int AppHost::Run( IApplication & ioApp )
{
  if ( !InitializeWindowAndContext() )
    return 1;

  int exitCode = 0;

  if ( !ioApp.RunCustomLoop(_Context, exitCode) )
  {
    exitCode = ioApp.OnInit(_Context);
    if ( 0 == exitCode )
    {
      double prevTime    = glfwGetTime();
      double accumulator = 0.0;
      const double fixedDt = std::max(0.001, _Config._FixedStepSeconds);

      while ( !glfwWindowShouldClose(_Context._Window.get()) && !_Context._ShouldQuit )
      {
        glfwPollEvents();

        const double now = glfwGetTime();
        const double dt  = std::clamp(now - prevTime, 0.0, 0.25);
        prevTime = now;

        _Context._DeltaTime   = dt;
        _Context._ElapsedTime = now;
        glfwGetFramebufferSize(_Context._Window.get(), &_Context._Width, &_Context._Height);

        if ( ( _Context._Width <= 0 ) || ( _Context._Height <= 0 ) )
          continue;

        _GpuSwapchain->WaitForCurrentFrame();

        if ( ( static_cast<uint32_t>(_Context._Width) != _GpuSwapchain->GetWidth() )
          || ( static_cast<uint32_t>(_Context._Height) != _GpuSwapchain->GetHeight() ) )
        {
          _GpuSwapchain->Resize(static_cast<uint32_t>(_Context._Width), static_cast<uint32_t>(_Context._Height));
        }

#if ( defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN ) || ( defined(RTRT_HAS_METAL) && RTRT_HAS_METAL )
        if ( _ImGuiVulkanInitialized )
        {
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
          ImGui_ImplVulkan_NewFrame();
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
          AppHostMetal_NewFrameImGui(_GpuSwapchain->GetNativePixelFormat());
#endif
          ImGui_ImplGlfw_NewFrame();
          ImGui::NewFrame();
        }
#endif

        accumulator += dt;
        while ( accumulator >= fixedDt )
        {
          ioApp.OnFixedUpdate(_Context, static_cast<float>(fixedDt));
          accumulator -= fixedDt;
        }

        ioApp.OnUpdate(_Context, static_cast<float>(dt));
        ioApp.OnRenderUI(_Context);

#if ( defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN ) || ( defined(RTRT_HAS_METAL) && RTRT_HAS_METAL )
        if ( _ImGuiVulkanInitialized )
          ImGui::Render();

        uint32_t imageIndex = 0u;
        bool needsResize = false;
        if ( _GpuSwapchain->AcquireNextImage(imageIndex, &needsResize) )
        {
          _Context._SwapchainImageIndex = imageIndex;
          _Context._SwapchainImage      = _GpuSwapchain->GetImageTexture(imageIndex);

          _RenderGraph->Reset();
          _RenderGraph->ImportTexture("SwapchainBackbuffer", _Context._SwapchainImage, Gpu::ResourceState::Undefined);

          ioApp.OnRenderVulkan(_Context, *_RenderGraph);
          const bool appRendered = ( _RenderGraph->GetPassCount() > 0u );

          if ( _ImGuiVulkanInitialized )
          {
            const Gpu::TextureHandle backbuffer = _Context._SwapchainImage;
            const uint32_t scW = _GpuSwapchain->GetWidth();
            const uint32_t scH = _GpuSwapchain->GetHeight();

            _RenderGraph->AddGraphicsPass(
              "ImGui_Overlay",
              { Gpu::PassResourceAccess::WriteTexture(backbuffer, Gpu::ResourceState::ColorAttachment) },
              [backbuffer, scW, scH, appRendered]( Gpu::CommandList & ioCmd ) {
                Gpu::RenderPassColorAttachment att;
                att._Texture = backbuffer;
                att._LoadOp  = appRendered ? Gpu::LoadOp::Load : Gpu::LoadOp::Clear;
                att._StoreOp = Gpu::StoreOp::Store;
                att._ClearColor[0] = 0.08f;
                att._ClearColor[1] = 0.09f;
                att._ClearColor[2] = 0.12f;
                att._ClearColor[3] = 1.0f;

                ioCmd.BeginRendering(scW, scH, { att });
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
                ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), static_cast<VkCommandBuffer>(ioCmd.GetNativeHandle()));
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
                AppHostMetal_RenderImGui(ImGui::GetDrawData(), ioCmd.GetNativeCommandBuffer(), ioCmd.GetNativeRenderEncoder());
#endif
                ioCmd.EndRendering();
              });
          }

          _RenderGraph->Compile();
          const Gpu::TextureHandle presentTex = _Context._SwapchainImage;
          const Gpu::ResourceState prePresentState = ( _RenderGraph->GetPassCount() > 0u )
            ? Gpu::ResourceState::ColorAttachment
            : Gpu::ResourceState::Undefined;

          bool presentResize = false;
          _GpuSwapchain->SubmitAndPresent(imageIndex, [&]( Gpu::CommandList & ioCmd ) {
            _RenderGraph->Execute(*_GpuDevice, ioCmd, true);
            ioCmd.Barrier(presentTex, prePresentState, Gpu::ResourceState::Present);
          }, &presentResize);

          _RenderGraph->CollectTimestamps(*_GpuDevice);
          needsResize = needsResize || presentResize;
        }

        if ( needsResize )
        {
          glfwGetFramebufferSize(_Context._Window.get(), &_Context._Width, &_Context._Height);
          if ( ( _Context._Width > 0 ) && ( _Context._Height > 0 ) )
            _GpuSwapchain->Resize(static_cast<uint32_t>(_Context._Width), static_cast<uint32_t>(_Context._Height));
        }
#endif
      }
    }

    if ( _GpuDevice && _GpuDevice->IsInitialized() )
      _GpuDevice->WaitIdle();

    ioApp.OnShutdown(_Context);
  }

  ShutdownWindowAndContext();
  return exitCode;
}

} // namespace RTRT::Framework
