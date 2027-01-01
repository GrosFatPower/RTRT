#include <RTRT/Framework/App/AppHost.h>

#include <RTRT/Assets/Vfs.h>
#include <RTRT/Gpu/CommandList.h>
#include <RTRT/Gpu/Device.h>
#include <RTRT/Gpu/RenderGraph.h>
#include <RTRT/Gpu/ShaderPack.h>
#include <RTRT/Gpu/SlangCompiler.h>
#include <RTRT/Gpu/Swapchain.h>

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
#include <volk.h>
#endif
#include <GLFW/glfw3.h>

#include "imgui.h"
#include "Texture.h"
#include "backends/imgui_impl_glfw.h"
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
#define IMGUI_IMPL_VULKAN_USE_VOLK
#include "backends/imgui_impl_vulkan.h"
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
#include "App/AppHostMetalBridge.h"
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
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

struct AppHost::LoadingArt
{
  ImTextureData _Background;
  ImTextureData _Logo;

  static void UpdateTexture( ImTextureData & ioTexture )
  {
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
    ImGui_ImplVulkan_UpdateTexture(&ioTexture);
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
    AppHostMetal_UpdateTexture(&ioTexture);
#endif
  }

  static void Load( const std::string & iPath, ImTextureData & oTexture )
  {
    Texture image;
    if ( iPath.empty() || !image.Load(iPath) )
      return;
    oTexture.Create(ImTextureFormat_RGBA32, image.GetWidth(), image.GetHeight());
    std::memcpy(oTexture.Pixels, image.GetUCData(), oTexture.GetSizeInBytes());
    UpdateTexture(oTexture);
    oTexture.DestroyPixels();
  }

  void Release( Gpu::Device & iDevice, uint32_t iImageCount )
  {
    iDevice.WaitIdle();
    for ( auto * texture : { &_Background, &_Logo } )
    {
      if ( texture->Status != ImTextureStatus_OK )
        continue;
      // The swapchain is idle, so no frame can still reference this texture.
      texture->UnusedFrames = static_cast<int>(std::max(2u, iImageCount));
      texture->SetStatus(ImTextureStatus_WantDestroy);
      UpdateTexture(*texture);
    }
  }
};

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
  // Auto-mount offline asset & shader packs when present
  {
    std::error_code ec;
    const std::string assetsPak = "Assets.rtrtpak";
    if ( std::filesystem::exists(assetsPak, ec) )
    {
      std::string pakErr;
      if ( !Assets::Vfs::Get().MountPak(assetsPak, &pakErr) )
        std::cerr << "AppHost : Failed to mount " << assetsPak << ": " << pakErr << std::endl;
    }

#if defined(RTRT_SHIPPING) && RTRT_SHIPPING
    Assets::Vfs::Get().SetAllowLooseFiles(false);
#endif

    const std::string shaderPackPath = "Shaders.rtrtpack";
    if ( Assets::Vfs::Get().Exists(shaderPackPath) || std::filesystem::exists(shaderPackPath, ec) )
    {
      auto pack = std::make_shared<Gpu::ShaderPack>();
      std::string spErr;
      if ( pack->LoadFromFile(shaderPackPath, &spErr) )
        Gpu::SlangCompiler::SetGlobalShaderPack(std::move(pack));
      else
        std::cerr << "AppHost : Failed to load " << shaderPackPath << ": " << spErr << std::endl;
    }
  }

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
  glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);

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

  if ( _Config._Visible )
  {
    if ( _ImGuiVulkanInitialized && !_Config._LoadingBackground.empty() )
    {
      _LoadingArt = std::make_unique<LoadingArt>();
      LoadingArt::Load(_Config._LoadingBackground, _LoadingArt->_Background);
      LoadingArt::Load(_Config._LoadingLogo, _LoadingArt->_Logo);
    }
    glfwShowWindow(rawWindow);
    glfwGetFramebufferSize(rawWindow, &_Context._Width, &_Context._Height);
    RenderLoadingFrame(0.02f, "Initializing graphics context...");
  }

  return true;
}

// ----------------------------------------------------------------------------
// RenderLoadingFrame
// Renders a lightweight ImGui progress overlay during OnInit so the window
// stays responsive and displays initialization progress.
// ----------------------------------------------------------------------------
void AppHost::RenderLoadingFrame( float iProgress, const char * iStatus )
{
#if ( defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN ) || ( defined(RTRT_HAS_METAL) && RTRT_HAS_METAL )
  if ( !_Config._Visible || !_ImGuiVulkanInitialized || !_GpuSwapchain || !_Context._Window || _Context._ShouldQuit )
    return;

  glfwPollEvents();
  if ( glfwWindowShouldClose(_Context._Window.get()) )
  {
    _Context._ShouldQuit = true;
    return;
  }

  glfwGetFramebufferSize(_Context._Window.get(), &_Context._Width, &_Context._Height);
  if ( ( _Context._Width <= 0 ) || ( _Context._Height <= 0 ) )
    return;

  _GpuSwapchain->WaitForCurrentFrame();

  if ( ( static_cast<uint32_t>(_Context._Width) != _GpuSwapchain->GetWidth() )
    || ( static_cast<uint32_t>(_Context._Height) != _GpuSwapchain->GetHeight() ) )
  {
    _GpuSwapchain->Resize(static_cast<uint32_t>(_Context._Width), static_cast<uint32_t>(_Context._Height));
  }

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  ImGui_ImplVulkan_NewFrame();
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
  AppHostMetal_NewFrameImGui(_GpuSwapchain->GetNativePixelFormat());
#endif
  ImGui_ImplGlfw_NewFrame();
  ImGui::NewFrame();

  const float progress = std::clamp(iProgress, 0.0f, 1.0f);
  const char * statusText = ( iStatus && iStatus[0] ) ? iStatus : "Loading...";

  const ImGuiViewport * viewport = ImGui::GetMainViewport();
  const ImVec2 vpPos  = viewport->Pos;
  const ImVec2 vpSize = viewport->Size;

  ImGui::SetNextWindowPos(vpPos);
  ImGui::SetNextWindowSize(vpSize);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.055f, 0.065f, 0.095f, 1.0f));

  const ImGuiWindowFlags flags =
    ImGuiWindowFlags_NoDecoration |
    ImGuiWindowFlags_NoMove |
    ImGuiWindowFlags_NoResize |
    ImGuiWindowFlags_NoSavedSettings |
    ImGuiWindowFlags_NoBringToFrontOnFocus |
    ImGuiWindowFlags_NoInputs;

  if ( ImGui::Begin("##RTRT_LoadingScreen", nullptr, flags) )
  {
    ImDrawList * drawList = ImGui::GetWindowDrawList();
    const bool hasArt = _LoadingArt && _LoadingArt->_Background.Status == ImTextureStatus_OK;
    if ( hasArt )
    {
      auto & bg = _LoadingArt->_Background;
      const float scale = std::max(vpSize.x / bg.Width, vpSize.y / bg.Height);
      const ImVec2 origin(vpPos.x + (vpSize.x - bg.Width * scale) * 0.5f,
                          vpPos.y + (vpSize.y - bg.Height * scale) * 0.5f);
      drawList->AddImage(bg.GetTexRef(), origin, ImVec2(origin.x + bg.Width * scale, origin.y + bg.Height * scale));

      const ImVec2 end(vpPos.x + vpSize.x, vpPos.y + vpSize.y);
      const ImU32 clear = IM_COL32(0, 0, 0, 0);
      const ImU32 dark = IM_COL32(0, 0, 0, 225);
      drawList->AddRectFilledMultiColor(ImVec2(vpPos.x, end.y - vpSize.y * 0.27f), end, clear, clear, dark, dark);
      auto & logo = _LoadingArt->_Logo;
      if ( logo.Status == ImTextureStatus_OK )
      {
        const float width = std::min(vpSize.x * 0.30f, vpSize.y * 0.55f);
        const float height = width * logo.Height / logo.Width;
        const float margin = vpSize.y * 0.035f;
        const ImVec2 topLeft(end.x - margin - width, vpPos.y + margin - height * 0.18f);
        drawList->AddImage(logo.GetTexRef(), topLeft, ImVec2(topLeft.x + width, topLeft.y + height));
      }
    }

    const float barWidth  = std::clamp(vpSize.x * 0.42f, 280.0f, 520.0f);
    const float barHeight = 14.0f;
    const float centerX   = vpPos.x + vpSize.x * 0.5f;
    const float centerY   = vpPos.y + vpSize.y * 0.5f;
    const float barLeft   = centerX - barWidth * 0.5f;
    const float barTop    = hasArt ? vpPos.y + vpSize.y * 0.93f : centerY + 8.0f;

    // Application title
    if ( !hasArt )
    {
      ImGui::SetWindowFontScale(1.45f);
      const ImVec2 titleSize = ImGui::CalcTextSize(_Config._Title.c_str());
      ImGui::SetCursorScreenPos(ImVec2(centerX - titleSize.x * 0.5f, barTop - 58.0f));
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.92f, 0.94f, 0.98f, 1.0f));
      ImGui::TextUnformatted(_Config._Title.c_str());
      ImGui::PopStyleColor();
      ImGui::SetWindowFontScale(1.0f);
    }

    // Status label (left) and percentage (right)
    char pctBuf[16];
    std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", static_cast<int>(progress * 100.0f + 0.5f));
    const ImVec2 pctSize = ImGui::CalcTextSize(pctBuf);

    ImGui::SetCursorScreenPos(ImVec2(barLeft, barTop - 24.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, hasArt ? ImVec4(1, 1, 1, 1) : ImVec4(0.68f, 0.74f, 0.84f, 1.0f));
    ImGui::TextUnformatted(statusText);
    ImGui::SetCursorScreenPos(ImVec2(barLeft + barWidth - pctSize.x, barTop - 24.0f));
    ImGui::TextUnformatted(pctBuf);
    ImGui::PopStyleColor();

    // Progress bar track + fill
    const float rounding = barHeight * 0.5f;
    const ImVec2 barMin(barLeft, barTop);
    const ImVec2 barMax(barLeft + barWidth, barTop + barHeight);
    drawList->AddRectFilled(barMin, barMax, IM_COL32(26, 31, 46, 255), rounding);
    drawList->AddRect(barMin, barMax, IM_COL32(52, 62, 88, 255), rounding, 0, 1.0f);

    const float fillWidth = barWidth * progress;
    if ( fillWidth > 1.0f )
    {
      const ImVec2 fillMax(barLeft + std::max(fillWidth, barHeight), barTop + barHeight);
      const ImVec2 clampedMax(std::min(fillMax.x, barMax.x), barMax.y);
      drawList->AddRectFilled(barMin, clampedMax, hasArt ? IM_COL32(255, 183, 41, 255) : IM_COL32(66, 142, 245, 255), rounding);
    }
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);

  ImGui::Render();

  uint32_t imageIndex = 0u;
  bool needsResize = false;
  if ( _GpuSwapchain->AcquireNextImage(imageIndex, &needsResize) )
  {
    _Context._SwapchainImageIndex = imageIndex;
    _Context._SwapchainImage      = _GpuSwapchain->GetImageTexture(imageIndex);

    _RenderGraph->Reset();
    _RenderGraph->ImportTexture("SwapchainBackbuffer", _Context._SwapchainImage, Gpu::ResourceState::Undefined);

    const Gpu::TextureHandle backbuffer = _Context._SwapchainImage;
    const uint32_t scW = _GpuSwapchain->GetWidth();
    const uint32_t scH = _GpuSwapchain->GetHeight();

    _RenderGraph->AddGraphicsPass(
      "ImGui_Loading",
      { Gpu::PassResourceAccess::WriteTexture(backbuffer, Gpu::ResourceState::ColorAttachment) },
      [backbuffer, scW, scH]( Gpu::CommandList & ioCmd ) {
        Gpu::RenderPassColorAttachment att;
        att._Texture = backbuffer;
        att._LoadOp  = Gpu::LoadOp::Clear;
        att._StoreOp = Gpu::StoreOp::Store;
        att._ClearColor[0] = 0.055f;
        att._ClearColor[1] = 0.065f;
        att._ClearColor[2] = 0.095f;
        att._ClearColor[3] = 1.0f;

        ioCmd.BeginRendering(scW, scH, { att });
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), static_cast<VkCommandBuffer>(ioCmd.GetNativeHandle()));
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
        AppHostMetal_RenderImGui(ImGui::GetDrawData(), ioCmd.GetNativeCommandBuffer(), ioCmd.GetNativeRenderEncoder());
#endif
        ioCmd.EndRendering();
      });

    _RenderGraph->Compile();

    bool presentResize = false;
    _GpuSwapchain->SubmitAndPresent(imageIndex, [&]( Gpu::CommandList & ioCmd ) {
      _RenderGraph->Execute(*_GpuDevice, ioCmd, true);
      ioCmd.Barrier(backbuffer, Gpu::ResourceState::ColorAttachment, Gpu::ResourceState::Present);
    }, &presentResize);

    needsResize = needsResize || presentResize;
  }

  if ( needsResize )
  {
    glfwGetFramebufferSize(_Context._Window.get(), &_Context._Width, &_Context._Height);
    if ( ( _Context._Width > 0 ) && ( _Context._Height > 0 ) )
      _GpuSwapchain->Resize(static_cast<uint32_t>(_Context._Width), static_cast<uint32_t>(_Context._Height));
  }
#else
  (void)iProgress;
  (void)iStatus;
#endif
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

  // Offline shader lookup also requires an initialized compiler wrapper.
  if ( Gpu::SlangCompiler::IsAvailable() || Gpu::SlangCompiler::GetGlobalShaderPack() )
  {
    if ( !_SlangCompiler->Initialize(&err) )
    {
      std::cerr << "AppHost : Shader initialization failed: " << err << std::endl;
      return false;
    }
  }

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
#if !defined(RTRT_SHIPPING) || !RTRT_SHIPPING
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
#endif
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
    _Context._ReportInitProgress = [this]( float iProgress, const char * iStatus ) {
      RenderLoadingFrame(iProgress, iStatus);
    };

    exitCode = ioApp.OnInit(_Context);

    if ( 0 == exitCode )
      RenderLoadingFrame(1.0f, "Ready");
    _Context._ReportInitProgress = nullptr;
    if ( _LoadingArt )
    {
      _LoadingArt->Release(*_GpuDevice, _GpuSwapchain->GetImageCount());
      _LoadingArt.reset();
    }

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
