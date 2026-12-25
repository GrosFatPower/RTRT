#ifndef _RTRT_Render_DlssUpscaler_
#define _RTRT_Render_DlssUpscaler_

#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/GpuTypes.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RenderSettings.h"
#include "MathUtil.h"

#include <cstdint>
#include <memory>
#include <string>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// DlssUpscaler Types (PIMPL-isolated; no NVIDIA Streamline headers in public API)
// ----------------------------------------------------------------------------

struct DlssOptimalSettings
{
  uint32_t _RenderWidth  = 0u;
  uint32_t _RenderHeight = 0u;
  float    _MipLodBias   = 0.0f;
};

struct DlssEvaluateInputs
{
  uint32_t           _RenderWidth          = 0u;
  uint32_t           _RenderHeight         = 0u;
  uint32_t           _DisplayWidth         = 0u;
  uint32_t           _DisplayHeight        = 0u;
  DlssMode           _Mode                 = DlssMode::Off;
  bool               _UseRayReconstruction = false;
  bool               _Reset                = false;
  uint32_t           _FrameIndex           = 0u;
  Vec2               _JitterOffsetPixels   = Vec2(0.0f);
  Vec2               _MvecScale            = Vec2(1.0f, 1.0f);
  bool               _DepthInverted        = false;
  bool               _Orthographic         = false;

  Mat4x4             _CameraViewToClip     = Mat4x4(1.0f);
  Mat4x4             _ClipToCameraView     = Mat4x4(1.0f);
  Mat4x4             _ClipToPrevClip       = Mat4x4(1.0f);
  Mat4x4             _PrevClipToClip       = Mat4x4(1.0f);
  Mat4x4             _WorldToCameraView    = Mat4x4(1.0f);
  Mat4x4             _CameraViewToWorld    = Mat4x4(1.0f);
  Vec3               _CameraPos            = Vec3(0.0f);
  Vec3               _CameraRight          = Vec3(1.0f, 0.0f, 0.0f);
  Vec3               _CameraUp             = Vec3(0.0f, 1.0f, 0.0f);
  Vec3               _CameraForward        = Vec3(0.0f, 0.0f, -1.0f);
  float              _CameraNear           = 0.05f;
  float              _CameraFar            = 500.0f;
  float              _CameraFovYRad        = 1.0472f;
  float              _CameraAspect         = 1.7778f;

  // Mandatory DLSS-SR / DLSS-RR inputs (VkImage via Gpu::TextureHandle)
  Gpu::TextureHandle _ColorIn;           // RGBA16F linear HDR @ renderRes
  Gpu::TextureHandle _ColorOut;          // RGBA16F linear HDR @ displayRes (Storage | Sampled)
  Gpu::TextureHandle _Depth;             // D32F or R32F @ renderRes
  Gpu::TextureHandle _MotionVectors;     // RG16F @ renderRes

  // Additional DLSS-RR guides @ renderRes (required when _UseRayReconstruction == true)
  Gpu::TextureHandle _DiffuseAlbedo;     // RGBA16F
  Gpu::TextureHandle _SpecularAlbedo;    // RGBA16F
  Gpu::TextureHandle _NormalRoughness;   // RGBA16F (xyz = world normal, w = linear roughness)
  Gpu::TextureHandle _SpecularHitDist;   // R16F (optional)
};

// ----------------------------------------------------------------------------
// DlssUpscaler
// Evaluates NVIDIA DLSS Super Resolution & Ray Reconstruction on RenderGraph.
// ----------------------------------------------------------------------------

class DlssUpscaler
{
public:

  DlssUpscaler();
  ~DlssUpscaler();

  DlssUpscaler( const DlssUpscaler & ) = delete;
  DlssUpscaler & operator=( const DlssUpscaler & ) = delete;

  bool Initialize( Gpu::Device & iDevice, uint32_t iViewportId = 0u );
  void Shutdown();

  bool IsInitialized() const;
  bool IsDlssSrSupported() const;
  bool IsDlssRrSupported() const;

  DlssOptimalSettings QueryOptimalSettings(
    uint32_t iDisplayWidth,
    uint32_t iDisplayHeight,
    DlssMode iMode,
    bool     iRayReconstruction = false ) const;

  static Vec2 ComputeHaltonJitter(
    uint32_t iFrameIndex,
    uint32_t iRenderWidth,
    uint32_t iDisplayWidth );

  bool RecordEvaluate(
    Gpu::RenderGraph &         ioGraph,
    const DlssEvaluateInputs & iInputs );

private:

  struct Impl;
  std::unique_ptr<Impl> _Impl;
};

} // namespace RTRT::Render

#endif // _RTRT_Render_DlssUpscaler_
