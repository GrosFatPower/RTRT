#ifndef _RTRT_Framework_IApplication_
#define _RTRT_Framework_IApplication_

#include <RTRT/Gpu/GpuTypes.h>

#include <cstdint>
#include <functional>
#include <memory>

struct GLFWwindow;

namespace RTRT::Gpu
{
class Device;
class Swapchain;
class RenderGraph;
class SlangCompiler;
}

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// AppContext
// Per-frame runtime context owned by AppHost and passed to IApplication.
// ----------------------------------------------------------------------------
struct AppContext
{
  std::shared_ptr<GLFWwindow> _Window;
  int                         _Width               = 1280;
  int                         _Height              = 720;
  double                      _DeltaTime           = 0.0;
  double                      _ElapsedTime         = 0.0;
  bool                        _ShouldQuit          = false;

  // Populated by AppHost (Vulkan 1.3 device, swapchain, Slang compiler)
  Gpu::Device *               _GpuDevice           = nullptr;
  Gpu::Swapchain *            _GpuSwapchain        = nullptr;
  Gpu::SlangCompiler *        _SlangCompiler       = nullptr;
  Gpu::TextureHandle          _SwapchainImage;
  uint32_t                    _SwapchainImageIndex = 0u;

  // Populated by AppHost during IApplication::OnInit() to display loading progress.
  using InitProgressCallback = std::function<void( float iProgress, const char * iStatus )>;
  InitProgressCallback        _ReportInitProgress;

  void ReportInitProgress( float iProgress, const char * iStatus ) const
  {
    if ( _ReportInitProgress )
      _ReportInitProgress(iProgress, iStatus);
  }
};

// ----------------------------------------------------------------------------
// IApplication
// Lifecycle interface implemented by RenderLab, FpsGame, and TetrisGame.
// ----------------------------------------------------------------------------
class IApplication
{
public:
  virtual ~IApplication() = default;

  virtual int  OnInit( AppContext & ioContext ) { (void)ioContext; return 0; }
  virtual void OnFixedUpdate( AppContext & ioContext, float iFixedDt ) { (void)ioContext; (void)iFixedDt; }
  virtual void OnUpdate( AppContext & ioContext, float iDeltaTime ) { (void)ioContext; (void)iDeltaTime; }
  virtual void OnRenderUI( AppContext & ioContext ) { (void)ioContext; }
  virtual void OnRenderVulkan( AppContext & ioContext, Gpu::RenderGraph & ioGraph ) { (void)ioContext; (void)ioGraph; }
  virtual void OnShutdown( AppContext & ioContext ) { (void)ioContext; }

  // Optional hook for legacy self-contained app loops during incremental migration.
  // Return true if the application handled its own loop and set oExitCode.
  virtual bool RunCustomLoop( AppContext & ioContext, int & oExitCode )
  {
    (void)ioContext;
    oExitCode = 0;
    return false;
  }
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_IApplication_ */
