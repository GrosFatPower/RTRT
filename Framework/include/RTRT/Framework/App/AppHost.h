#ifndef _RTRT_Framework_AppHost_
#define _RTRT_Framework_AppHost_

#include <RTRT/Framework/App/IApplication.h>

#include <memory>
#include <string>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// GraphicsApi
// ----------------------------------------------------------------------------
enum class GraphicsApi
{
  Vulkan13 = 0
};

// ----------------------------------------------------------------------------
// AppHostConfig
// ----------------------------------------------------------------------------
struct AppHostConfig
{
  std::string _Title               = "RTRT";
  int         _Width               = 1280;
  int         _Height              = 720;
  double      _FixedStepSeconds    = 1.0 / 60.0;
  bool        _VSync               = true;
  bool        _Visible             = true;
  bool        _ManageImGuiInVulkan = true;
  GraphicsApi _GraphicsApi         = GraphicsApi::Vulkan13;
  std::string _LoadingBackground;
  std::string _LoadingLogo;
};

// ----------------------------------------------------------------------------
// AppHost
// Owns GLFW windowing, Vulkan 1.3 graphics context initialization (Device +
// Swapchain + imgui_impl_vulkan), fixed-timestep loop, and clean teardown.
// ----------------------------------------------------------------------------
class AppHost
{
public:
  explicit AppHost( const AppHostConfig & iConfig = {} );
  ~AppHost();

  int Run( IApplication & ioApp );

  const AppHostConfig & GetConfig() const noexcept { return _Config; }

private:
  struct LoadingArt;
  std::unique_ptr<LoadingArt> _LoadingArt;
  bool InitializeWindowAndContext();
  bool InitializeVulkanBackend();
  void RenderLoadingFrame( float iProgress, const char * iStatus );
  void ShutdownVulkanBackend();
  void ShutdownWindowAndContext();

  AppHostConfig                       _Config;
  AppContext                          _Context;
  std::unique_ptr<Gpu::Device>        _GpuDevice;
  std::unique_ptr<Gpu::Swapchain>     _GpuSwapchain;
  std::unique_ptr<Gpu::SlangCompiler> _SlangCompiler;
  std::unique_ptr<Gpu::RenderGraph>   _RenderGraph;
  uint32_t                            _SwapchainVkColorFormat = 0u;
  bool                                _GlfwInitialized        = false;
  bool                                _ImGuiVulkanInitialized = false;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_AppHost_ */
