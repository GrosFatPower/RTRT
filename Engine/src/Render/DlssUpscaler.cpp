#include "RTRT/Render/DlssUpscaler.h"

#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
#include "Gpu/Vulkan/VulkanInternal.h"
#include "Gpu/Vulkan/StreamlineContext.h"
#endif
#include "RTRT/Gpu/CommandList.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)
#include <sl.h>
#include <sl_dlss.h>
#include <sl_dlss_d.h>
#include <sl_helpers_vk.h>
#endif

namespace RTRT::Render
{

namespace
{

float Halton( uint32_t iIndex, uint32_t iBase )
{
  float f = 1.0f;
  float r = 0.0f;
  uint32_t idx = iIndex;
  while ( idx > 0u )
  {
    f /= static_cast<float>(iBase);
    r += f * static_cast<float>(idx % iBase);
    idx /= iBase;
  }
  return r;
}

float FallbackScaleForMode( DlssMode iMode )
{
  switch ( iMode )
  {
    case DlssMode::DLAA:             return 1.0f;
    case DlssMode::Quality:          return 0.666667f;
    case DlssMode::Balanced:         return 0.58f;
    case DlssMode::Performance:      return 0.50f;
    case DlssMode::UltraPerformance: return 0.333333f;
    case DlssMode::Off:
    default:                         return 1.0f;
  }
}

#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)

sl::DLSSMode ToSlDlssMode( DlssMode iMode )
{
  switch ( iMode )
  {
    case DlssMode::DLAA:             return sl::DLSSMode::eDLAA;
    case DlssMode::Quality:          return sl::DLSSMode::eMaxQuality;
    case DlssMode::Balanced:         return sl::DLSSMode::eBalanced;
    case DlssMode::Performance:      return sl::DLSSMode::eMaxPerformance;
    case DlssMode::UltraPerformance: return sl::DLSSMode::eUltraPerformance;
    case DlssMode::Off:
    default:                         return sl::DLSSMode::eOff;
  }
}

// Convert GLM column-major (column-vector) mat4 to Streamline row-major (row-vector) float4x4.
// Since (M * v)^T = v^T * M^T, direct float-by-float copy converts column-vector M to row-vector M^T.
sl::float4x4 ToSlMatrix( const Mat4x4 & iM )
{
  sl::float4x4 out{};
  for ( uint32_t r = 0u; r < 4u; ++r )
    out[r] = sl::float4(iM[r][0], iM[r][1], iM[r][2], iM[r][3]);
  return out;
}

sl::float3 ToSlFloat3( const Vec3 & iV )
{
  return sl::float3(iV.x, iV.y, iV.z);
}

sl::float2 ToSlFloat2( const Vec2 & iV )
{
  return sl::float2(iV.x, iV.y);
}

VkFormat ToVkFormatLocal( Gpu::Format iFmt )
{
  switch ( iFmt )
  {
    case Gpu::Format::R8Unorm:        return VK_FORMAT_R8_UNORM;
    case Gpu::Format::RG8Unorm:       return VK_FORMAT_R8G8_UNORM;
    case Gpu::Format::RGBA8Unorm:     return VK_FORMAT_R8G8B8A8_UNORM;
    case Gpu::Format::RGBA8Srgb:      return VK_FORMAT_R8G8B8A8_SRGB;
    case Gpu::Format::BGRA8Unorm:     return VK_FORMAT_B8G8R8A8_UNORM;
    case Gpu::Format::BGRA8Srgb:      return VK_FORMAT_B8G8R8A8_SRGB;
    case Gpu::Format::R16Float:       return VK_FORMAT_R16_SFLOAT;
    case Gpu::Format::RG16Float:      return VK_FORMAT_R16G16_SFLOAT;
    case Gpu::Format::RGBA16Float:    return VK_FORMAT_R16G16B16A16_SFLOAT;
    case Gpu::Format::R32Float:       return VK_FORMAT_R32_SFLOAT;
    case Gpu::Format::RG32Float:      return VK_FORMAT_R32G32_SFLOAT;
    case Gpu::Format::RGBA32Float:    return VK_FORMAT_R32G32B32A32_SFLOAT;
    case Gpu::Format::R32Uint:        return VK_FORMAT_R32_UINT;
    case Gpu::Format::D32Float:       return VK_FORMAT_D32_SFLOAT;
    case Gpu::Format::D24UnormS8Uint: return VK_FORMAT_D24_UNORM_S8_UINT;
    default:                          return VK_FORMAT_UNDEFINED;
  }
}

VkImageUsageFlags ToVkUsageLocal( Gpu::TextureUsage iUsage )
{
  VkImageUsageFlags flags = 0;
  if ( Gpu::HasFlag(iUsage, Gpu::TextureUsage::Sampled) )                flags |= VK_IMAGE_USAGE_SAMPLED_BIT;
  if ( Gpu::HasFlag(iUsage, Gpu::TextureUsage::Storage) )                flags |= VK_IMAGE_USAGE_STORAGE_BIT;
  if ( Gpu::HasFlag(iUsage, Gpu::TextureUsage::ColorAttachment) )        flags |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  if ( Gpu::HasFlag(iUsage, Gpu::TextureUsage::DepthStencilAttachment) ) flags |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
  if ( Gpu::HasFlag(iUsage, Gpu::TextureUsage::TransferSrc) )            flags |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  if ( Gpu::HasFlag(iUsage, Gpu::TextureUsage::TransferDst) )            flags |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  return flags;
}

bool FillSlResource(
  Gpu::Device &      iDevice,
  Gpu::TextureHandle iHandle,
  VkImageLayout      iLayout,
  sl::Resource &     oRes )
{
  if ( !iHandle.IsValid() )
    return false;
  Gpu::Device::Impl * impl = iDevice.GetImpl();
  if ( !impl || !impl->_TextureAlloc.IsAlive(iHandle) )
    return false;
  const Gpu::GpuTextureRecord & rec = impl->_Textures.Get(iHandle);
  if ( ( rec._Image == VK_NULL_HANDLE ) || ( rec._ImageView == VK_NULL_HANDLE ) )
    return false;

  oRes = sl::Resource(
    sl::ResourceType::eTex2d,
    reinterpret_cast<void *>(rec._Image),
    nullptr,
    reinterpret_cast<void *>(rec._ImageView),
    static_cast<uint32_t>(iLayout));
  oRes.width        = rec._Desc._Width;
  oRes.height       = rec._Desc._Height;
  oRes.nativeFormat = static_cast<uint32_t>(ToVkFormatLocal(rec._Desc._Format));
  oRes.mipLevels    = std::max(1u, rec._Desc._MipLevels);
  oRes.arrayLayers  = std::max(1u, rec._Desc._ArrayLayers);
  oRes.usage        = static_cast<uint32_t>(ToVkUsageLocal(rec._Desc._Usage));
  oRes.flags        = 0u;
  return true;
}

#endif

} // namespace

// ----------------------------------------------------------------------------
// DlssUpscaler::Impl
// ----------------------------------------------------------------------------

struct DlssUpscaler::Impl
{
  Gpu::Device * _Device         = nullptr;
  uint32_t      _ViewportId     = 0u;
  bool          _Initialized    = false;
  bool          _HasSr          = false;
  bool          _HasRr          = false;
  DlssMode      _LastMode       = DlssMode::Off;
  bool          _LastUseRr      = false;
  uint32_t      _LastRenderW    = 0u;
  uint32_t      _LastRenderH    = 0u;
  uint32_t      _LastDisplayW   = 0u;
  uint32_t      _LastDisplayH   = 0u;

#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)
  PFun_slGetNewFrameToken *      _FnGetNewFrameToken  = nullptr;
  PFun_slSetConstants *          _FnSetConstants      = nullptr;
  PFun_slSetTagForFrame *        _FnSetTagForFrame    = nullptr;
  PFun_slEvaluateFeature *       _FnEvaluateFeature   = nullptr;
  PFun_slGetFeatureFunction *    _FnGetFeatureFunc    = nullptr;
  PFun_slFreeResources *         _FnFreeResources     = nullptr;

  PFun_slDLSSGetOptimalSettings *  _FnDlssOptimal     = nullptr;
  PFun_slDLSSSetOptions *          _FnDlssSetOptions  = nullptr;
  PFun_slDLSSDGetOptimalSettings * _FnDlssdOptimal    = nullptr;
  PFun_slDLSSDSetOptions *         _FnDlssdSetOptions = nullptr;
#endif
};

// ----------------------------------------------------------------------------
// DlssUpscaler
// ----------------------------------------------------------------------------

DlssUpscaler::DlssUpscaler()
  : _Impl(std::make_unique<Impl>())
{
}

DlssUpscaler::~DlssUpscaler()
{
  Shutdown();
}

bool DlssUpscaler::Initialize( Gpu::Device & iDevice, uint32_t iViewportId )
{
  Shutdown();
  _Impl->_Device     = &iDevice;
  _Impl->_ViewportId = iViewportId;

#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)
  Gpu::Device::Impl * devImpl = iDevice.GetImpl();
  if ( !devImpl || !devImpl->_Streamline || !devImpl->_Streamline->IsDeviceBound() )
    return false;

  const Gpu::StreamlineContext & slCtx = *devImpl->_Streamline;
  _Impl->_FnGetNewFrameToken = reinterpret_cast<PFun_slGetNewFrameToken *>(slCtx.GetCoreSymbol("slGetNewFrameToken"));
  _Impl->_FnSetConstants     = reinterpret_cast<PFun_slSetConstants *>(slCtx.GetCoreSymbol("slSetConstants"));
  _Impl->_FnSetTagForFrame   = reinterpret_cast<PFun_slSetTagForFrame *>(slCtx.GetCoreSymbol("slSetTagForFrame"));
  _Impl->_FnEvaluateFeature  = reinterpret_cast<PFun_slEvaluateFeature *>(slCtx.GetCoreSymbol("slEvaluateFeature"));
  _Impl->_FnGetFeatureFunc   = reinterpret_cast<PFun_slGetFeatureFunction *>(slCtx.GetCoreSymbol("slGetFeatureFunction"));
  _Impl->_FnFreeResources    = reinterpret_cast<PFun_slFreeResources *>(slCtx.GetCoreSymbol("slFreeResources"));

  if ( !_Impl->_FnGetNewFrameToken || !_Impl->_FnSetConstants || !_Impl->_FnSetTagForFrame
    || !_Impl->_FnEvaluateFeature || !_Impl->_FnGetFeatureFunc )
    return false;

  if ( slCtx.HasDlssSr() )
  {
    void * fnOpt = nullptr;
    void * fnSet = nullptr;
    if ( ( _Impl->_FnGetFeatureFunc(sl::kFeatureDLSS, "slDLSSGetOptimalSettings", fnOpt) == sl::Result::eOk )
      && ( _Impl->_FnGetFeatureFunc(sl::kFeatureDLSS, "slDLSSSetOptions", fnSet) == sl::Result::eOk ) )
    {
      _Impl->_FnDlssOptimal    = reinterpret_cast<PFun_slDLSSGetOptimalSettings *>(fnOpt);
      _Impl->_FnDlssSetOptions = reinterpret_cast<PFun_slDLSSSetOptions *>(fnSet);
      _Impl->_HasSr            = true;
    }
  }

  if ( slCtx.HasDlssRr() )
  {
    void * fnOpt = nullptr;
    void * fnSet = nullptr;
    if ( ( _Impl->_FnGetFeatureFunc(sl::kFeatureDLSS_RR, "slDLSSDGetOptimalSettings", fnOpt) == sl::Result::eOk )
      && ( _Impl->_FnGetFeatureFunc(sl::kFeatureDLSS_RR, "slDLSSDSetOptions", fnSet) == sl::Result::eOk ) )
    {
      _Impl->_FnDlssdOptimal    = reinterpret_cast<PFun_slDLSSDGetOptimalSettings *>(fnOpt);
      _Impl->_FnDlssdSetOptions = reinterpret_cast<PFun_slDLSSDSetOptions *>(fnSet);
      _Impl->_HasRr             = true;
    }
  }

  _Impl->_Initialized = _Impl->_HasSr || _Impl->_HasRr;
  return _Impl->_Initialized;
#else
  return false;
#endif
}

void DlssUpscaler::Shutdown()
{
  if ( !_Impl )
    return;

#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)
  if ( _Impl->_Initialized && _Impl->_Device && _Impl->_Device->IsInitialized() && _Impl->_FnFreeResources )
  {
    _Impl->_Device->WaitIdle();
    const sl::ViewportHandle vp(_Impl->_ViewportId);
    if ( _Impl->_HasSr )
      _Impl->_FnFreeResources(sl::kFeatureDLSS, vp);
    if ( _Impl->_HasRr )
      _Impl->_FnFreeResources(sl::kFeatureDLSS_RR, vp);
  }
#endif

  _Impl->_Device       = nullptr;
  _Impl->_Initialized  = false;
  _Impl->_HasSr        = false;
  _Impl->_HasRr        = false;
  _Impl->_LastMode     = DlssMode::Off;
  _Impl->_LastUseRr    = false;
  _Impl->_LastRenderW  = 0u;
  _Impl->_LastRenderH  = 0u;
  _Impl->_LastDisplayW = 0u;
  _Impl->_LastDisplayH = 0u;
}

bool DlssUpscaler::IsInitialized() const     { return _Impl && _Impl->_Initialized; }
bool DlssUpscaler::IsDlssSrSupported() const { return _Impl && _Impl->_HasSr; }
bool DlssUpscaler::IsDlssRrSupported() const { return _Impl && _Impl->_HasRr; }

DlssOptimalSettings DlssUpscaler::QueryOptimalSettings(
  uint32_t iDisplayWidth,
  uint32_t iDisplayHeight,
  DlssMode iMode,
  bool     iRayReconstruction ) const
{
  DlssOptimalSettings out;
  out._RenderWidth  = std::max(1u, iDisplayWidth);
  out._RenderHeight = std::max(1u, iDisplayHeight);
  out._MipLodBias   = 0.0f;

  if ( ( iMode == DlssMode::Off ) || ( iDisplayWidth == 0u ) || ( iDisplayHeight == 0u ) )
    return out;

#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)
  if ( _Impl && _Impl->_Initialized )
  {
    if ( iRayReconstruction && _Impl->_HasRr && _Impl->_FnDlssdOptimal )
    {
      sl::DLSSDOptions opts{};
      opts.mode         = ToSlDlssMode(iMode);
      opts.outputWidth  = iDisplayWidth;
      opts.outputHeight = iDisplayHeight;
      sl::DLSSDOptimalSettings slOpt{};
      if ( ( _Impl->_FnDlssdOptimal(opts, slOpt) == sl::Result::eOk )
        && ( slOpt.optimalRenderWidth > 0u ) && ( slOpt.optimalRenderHeight > 0u ) )
      {
        out._RenderWidth  = slOpt.optimalRenderWidth;
        out._RenderHeight = slOpt.optimalRenderHeight;
        out._MipLodBias   = std::log2(static_cast<float>(out._RenderWidth) / static_cast<float>(iDisplayWidth)) - 1.0f;
        return out;
      }
    }
    else if ( _Impl->_HasSr && _Impl->_FnDlssOptimal )
    {
      sl::DLSSOptions opts{};
      opts.mode         = ToSlDlssMode(iMode);
      opts.outputWidth  = iDisplayWidth;
      opts.outputHeight = iDisplayHeight;
      sl::DLSSOptimalSettings slOpt{};
      if ( ( _Impl->_FnDlssOptimal(opts, slOpt) == sl::Result::eOk )
        && ( slOpt.optimalRenderWidth > 0u ) && ( slOpt.optimalRenderHeight > 0u ) )
      {
        out._RenderWidth  = slOpt.optimalRenderWidth;
        out._RenderHeight = slOpt.optimalRenderHeight;
        out._MipLodBias   = std::log2(static_cast<float>(out._RenderWidth) / static_cast<float>(iDisplayWidth)) - 1.0f;
        return out;
      }
    }
  }
#else
  (void)iRayReconstruction;
#endif

  const float scale = FallbackScaleForMode(iMode);
  out._RenderWidth  = std::max(64u, static_cast<uint32_t>(std::round(static_cast<float>(iDisplayWidth) * scale)));
  out._RenderHeight = std::max(64u, static_cast<uint32_t>(std::round(static_cast<float>(iDisplayHeight) * scale)));
  out._MipLodBias   = std::log2(static_cast<float>(out._RenderWidth) / static_cast<float>(iDisplayWidth)) - 1.0f;
  return out;
}

Vec2 DlssUpscaler::ComputeHaltonJitter(
  uint32_t iFrameIndex,
  uint32_t iRenderWidth,
  uint32_t iDisplayWidth )
{
  const float scale = static_cast<float>(std::max(1u, iDisplayWidth)) / static_cast<float>(std::max(1u, iRenderWidth));
  const uint32_t phaseCount = std::max(8u, static_cast<uint32_t>(std::ceil(8.0f * scale * scale)));
  const uint32_t sampleIdx  = ( iFrameIndex % phaseCount ) + 1u;
  return Vec2(Halton(sampleIdx, 2u) - 0.5f, Halton(sampleIdx, 3u) - 0.5f);
}

bool DlssUpscaler::RecordEvaluate(
  Gpu::RenderGraph &         ioGraph,
  const DlssEvaluateInputs & iInputs )
{
#if defined(RTRT_HAS_DLSS) && RTRT_HAS_DLSS && defined(_WIN32)
  if ( !_Impl || !_Impl->_Initialized || !_Impl->_Device )
    return false;
  if ( ( iInputs._Mode == DlssMode::Off ) || !iInputs._ColorIn.IsValid() || !iInputs._ColorOut.IsValid()
    || !iInputs._Depth.IsValid() || !iInputs._MotionVectors.IsValid() )
    return false;

  const bool useRr = iInputs._UseRayReconstruction && _Impl->_HasRr
                  && iInputs._DiffuseAlbedo.IsValid() && iInputs._SpecularAlbedo.IsValid() && iInputs._NormalRoughness.IsValid();
  if ( !useRr && !_Impl->_HasSr )
    return false;

  Gpu::Device * device = _Impl->_Device;
  Impl * impl          = _Impl.get();
  const DlssEvaluateInputs inputs = iInputs;

  // Streamline/NGX destroys and recreates internal Vulkan resources whenever DLSS mode,
  // feature (SR vs RR), or input/output resolution changes. Drain in-flight GPU work first
  // so no previous command buffer is still executing slEvaluateFeature on those resources.
  const bool configChanged = ( impl->_LastMode != inputs._Mode )
                          || ( impl->_LastUseRr != useRr )
                          || ( impl->_LastRenderW != inputs._RenderWidth )
                          || ( impl->_LastRenderH != inputs._RenderHeight )
                          || ( impl->_LastDisplayW != inputs._DisplayWidth )
                          || ( impl->_LastDisplayH != inputs._DisplayHeight );
  if ( configChanged )
  {
    if ( impl->_LastMode != DlssMode::Off )
      device->WaitIdle();
    impl->_LastMode     = inputs._Mode;
    impl->_LastUseRr    = useRr;
    impl->_LastRenderW  = inputs._RenderWidth;
    impl->_LastRenderH  = inputs._RenderHeight;
    impl->_LastDisplayW = inputs._DisplayWidth;
    impl->_LastDisplayH = inputs._DisplayHeight;
  }

  const Gpu::TextureDesc depthDesc = device->GetTextureDesc(inputs._Depth);
  const bool depthIsDepthFmt = ( depthDesc._Format == Gpu::Format::D32Float ) || ( depthDesc._Format == Gpu::Format::D24UnormS8Uint );

  std::vector<Gpu::PassResourceAccess> accesses =
  {
    Gpu::PassResourceAccess::ReadTexture(inputs._ColorIn,       Gpu::ResourceState::ShaderRead),
    Gpu::PassResourceAccess::ReadTexture(inputs._Depth,         depthIsDepthFmt ? Gpu::ResourceState::DepthStencilRead : Gpu::ResourceState::ShaderRead),
    Gpu::PassResourceAccess::ReadTexture(inputs._MotionVectors, Gpu::ResourceState::ShaderRead),
    Gpu::PassResourceAccess::WriteTexture(inputs._ColorOut,     Gpu::ResourceState::StorageReadWrite)
  };
  if ( useRr )
  {
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(inputs._DiffuseAlbedo,   Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(inputs._SpecularAlbedo,  Gpu::ResourceState::ShaderRead));
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(inputs._NormalRoughness, Gpu::ResourceState::ShaderRead));
    if ( inputs._SpecularHitDist.IsValid() )
      accesses.push_back(Gpu::PassResourceAccess::ReadTexture(inputs._SpecularHitDist, Gpu::ResourceState::ShaderRead));
  }

  ioGraph.AddComputePass(
    useRr ? "NVIDIA_DLSS_RR" : "NVIDIA_DLSS_SR",
    std::move(accesses),
    [device, impl, inputs, useRr, depthIsDepthFmt]( Gpu::CommandList & ioCmd ) {
      sl::FrameToken * frameToken = nullptr;
      const uint32_t frameIdx = inputs._FrameIndex;
      if ( impl->_FnGetNewFrameToken(frameToken, &frameIdx) != sl::Result::eOk || !frameToken )
        return;

      const sl::ViewportHandle viewport(impl->_ViewportId);

      sl::Constants consts{};
      consts.cameraViewToClip       = ToSlMatrix(inputs._CameraViewToClip);
      consts.clipToCameraView       = ToSlMatrix(inputs._ClipToCameraView);
      consts.clipToPrevClip         = ToSlMatrix(inputs._ClipToPrevClip);
      consts.prevClipToClip         = ToSlMatrix(inputs._PrevClipToClip);
      consts.jitterOffset           = ToSlFloat2(inputs._JitterOffsetPixels);
      consts.mvecScale              = ToSlFloat2(inputs._MvecScale);
      consts.cameraPos              = ToSlFloat3(inputs._CameraPos);
      consts.cameraUp               = ToSlFloat3(inputs._CameraUp);
      consts.cameraRight            = ToSlFloat3(inputs._CameraRight);
      consts.cameraFwd              = ToSlFloat3(inputs._CameraForward);
      consts.cameraNear             = inputs._CameraNear;
      consts.cameraFar              = inputs._CameraFar;
      consts.cameraFOV              = inputs._CameraFovYRad;
      consts.cameraAspectRatio      = inputs._CameraAspect;
      consts.depthInverted          = inputs._DepthInverted ? sl::Boolean::eTrue : sl::Boolean::eFalse;
      consts.cameraMotionIncluded   = sl::Boolean::eTrue;
      consts.motionVectors3D        = sl::Boolean::eFalse;
      consts.reset                  = inputs._Reset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
      consts.orthographicProjection = inputs._Orthographic ? sl::Boolean::eTrue : sl::Boolean::eFalse;
      consts.motionVectorsDilated   = sl::Boolean::eFalse;
      consts.motionVectorsJittered  = sl::Boolean::eFalse;

      if ( impl->_FnSetConstants(consts, *frameToken, viewport) != sl::Result::eOk )
        return;

      if ( useRr )
      {
        sl::DLSSDOptions rrOpts{};
        rrOpts.mode                = ToSlDlssMode(inputs._Mode);
        rrOpts.outputWidth         = inputs._DisplayWidth;
        rrOpts.outputHeight        = inputs._DisplayHeight;
        rrOpts.colorBuffersHDR     = sl::Boolean::eTrue;
        rrOpts.normalRoughnessMode = sl::DLSSDNormalRoughnessMode::ePacked;
        rrOpts.worldToCameraView   = ToSlMatrix(inputs._WorldToCameraView);
        rrOpts.cameraViewToWorld   = ToSlMatrix(inputs._CameraViewToWorld);
        if ( impl->_FnDlssdSetOptions(viewport, rrOpts) != sl::Result::eOk )
          return;
      }
      else
      {
        sl::DLSSOptions srOpts{};
        srOpts.mode            = ToSlDlssMode(inputs._Mode);
        srOpts.outputWidth     = inputs._DisplayWidth;
        srOpts.outputHeight    = inputs._DisplayHeight;
        srOpts.colorBuffersHDR = sl::Boolean::eTrue;
        if ( impl->_FnDlssSetOptions(viewport, srOpts) != sl::Result::eOk )
          return;
      }

      const sl::Extent renderExt{ 0u, 0u, inputs._RenderWidth,  inputs._RenderHeight  };
      const sl::Extent displayExt{ 0u, 0u, inputs._DisplayWidth, inputs._DisplayHeight };

      sl::Resource resColorIn(sl::ResourceType::eTex2d, nullptr);
      sl::Resource resColorOut(sl::ResourceType::eTex2d, nullptr);
      sl::Resource resDepth(sl::ResourceType::eTex2d, nullptr);
      sl::Resource resMotion(sl::ResourceType::eTex2d, nullptr);
      sl::Resource resDiffAlb(sl::ResourceType::eTex2d, nullptr);
      sl::Resource resSpecAlb(sl::ResourceType::eTex2d, nullptr);
      sl::Resource resNrmRough(sl::ResourceType::eTex2d, nullptr);
      sl::Resource resHitDist(sl::ResourceType::eTex2d, nullptr);

      const VkImageLayout depthLayout = depthIsDepthFmt
        ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
        : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

      if ( !FillSlResource(*device, inputs._ColorIn,       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, resColorIn)
        || !FillSlResource(*device, inputs._ColorOut,      VK_IMAGE_LAYOUT_GENERAL,                  resColorOut)
        || !FillSlResource(*device, inputs._Depth,         depthLayout,                              resDepth)
        || !FillSlResource(*device, inputs._MotionVectors, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, resMotion) )
        return;

      std::vector<sl::ResourceTag> tags;
      tags.reserve(8u);
      tags.emplace_back(&resColorIn,  sl::kBufferTypeScalingInputColor,  sl::ResourceLifecycle::eValidUntilEvaluate, &renderExt);
      tags.emplace_back(&resColorOut, sl::kBufferTypeScalingOutputColor, sl::ResourceLifecycle::eValidUntilEvaluate, &displayExt);
      tags.emplace_back(&resDepth,    sl::kBufferTypeDepth,              sl::ResourceLifecycle::eValidUntilEvaluate, &renderExt);
      tags.emplace_back(&resMotion,   sl::kBufferTypeMotionVectors,      sl::ResourceLifecycle::eValidUntilEvaluate, &renderExt);

      if ( useRr )
      {
        if ( !FillSlResource(*device, inputs._DiffuseAlbedo,   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, resDiffAlb)
          || !FillSlResource(*device, inputs._SpecularAlbedo,  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, resSpecAlb)
          || !FillSlResource(*device, inputs._NormalRoughness, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, resNrmRough) )
          return;

        tags.emplace_back(&resDiffAlb,  sl::kBufferTypeAlbedo,          sl::ResourceLifecycle::eValidUntilEvaluate, &renderExt);
        tags.emplace_back(&resSpecAlb,  sl::kBufferTypeSpecularAlbedo,  sl::ResourceLifecycle::eValidUntilEvaluate, &renderExt);
        tags.emplace_back(&resNrmRough, sl::kBufferTypeNormalRoughness, sl::ResourceLifecycle::eValidUntilEvaluate, &renderExt);

        if ( inputs._SpecularHitDist.IsValid()
          && FillSlResource(*device, inputs._SpecularHitDist, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, resHitDist) )
        {
          tags.emplace_back(&resHitDist, sl::kBufferTypeSpecularHitDistance, sl::ResourceLifecycle::eValidUntilEvaluate, &renderExt);
        }
      }

      auto * slCmdBuf = static_cast<sl::CommandBuffer *>(ioCmd.GetNativeHandle());
      if ( impl->_FnSetTagForFrame(*frameToken, viewport, tags.data(), static_cast<uint32_t>(tags.size()), slCmdBuf) != sl::Result::eOk )
        return;

      const sl::BaseStructure * evalInputs[] = { &viewport };
      impl->_FnEvaluateFeature(
        useRr ? sl::kFeatureDLSS_RR : sl::kFeatureDLSS,
        *frameToken,
        evalInputs,
        1u,
        slCmdBuf);
    });

  return true;
#else
  (void)ioGraph;
  (void)iInputs;
  return false;
#endif
}

} // namespace RTRT::Render
