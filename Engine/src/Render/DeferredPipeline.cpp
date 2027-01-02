#include "RTRT/Render/DeferredPipeline.h"
#include "RTRT/Render/DecalSystem.h"
#include "RTRT/Render/ParticleSystem.h"

#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>
#include <cstring>
#include <limits>
#include <iostream>
#include <utility>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// GPU-aligned Camera & Push Constant Layouts (match Shaders/Slang/Deferred/*.slang)
// ----------------------------------------------------------------------------

namespace
{

struct alignas(16) DeferredCameraGpu
{
  Mat4x4   _ViewProj           = Mat4x4(1.0f);
  Mat4x4   _InvViewProj        = Mat4x4(1.0f);
  Mat4x4   _PrevViewProj       = Mat4x4(1.0f);
  float    _CameraPos[3]       = { 0.0f, 0.0f, 3.0f };
  float    _Near               = 0.1f;
  float    _BackgroundColor[3] = { 0.05f, 0.08f, 0.14f };
  float    _Far                = 200.0f;
  float    _Exposure           = 1.0f;
  uint32_t _ToneMapping        = 1u;
  uint32_t _Width              = 0u;
  uint32_t _Height             = 0u;
  uint32_t _EnvMapTexIdx       = 0xFFFFFFFFu;
  uint32_t _EnvMapSamplerIdx   = 0u;
  float    _SkyRotationRad     = 0.0f;
  uint32_t _ShowLights         = 0u;
  Mat4x4   _UnjitteredViewProj = Mat4x4(1.0f);
  uint64_t _SkyParamsAddr      = 0u;
  uint64_t _SkyPad             = 0u;
  Mat4x4   _SunViewProj        = Mat4x4(1.0f);
  uint32_t _StaticSunMap       = 0u;
  uint32_t _DynamicSunMap      = 0u;
};
static_assert(sizeof(DeferredCameraGpu) == 416u, "DeferredCameraGpu layout check");

struct alignas(16) SunShadowPush
{
  Mat4x4   _LightViewProj;
  uint64_t _VerticesAddr;
  uint64_t _InstancesAddr;
  uint32_t _InstanceIndex = 0u;
};

struct GBufferPushParams
{
  uint64_t _VerticesAddr      = 0u;
  uint64_t _InstancesAddr     = 0u;
  uint64_t _MaterialsAddr     = 0u;
  uint64_t _CameraAddr        = 0u;
  uint32_t _InstanceIndex     = 0u;
  uint32_t _DefaultSamplerIdx = 0u;
  uint32_t _VelocityOffset    = 0u;
  float    _DeltaSeconds      = 0.0f;
  uint64_t _PackedAddr        = 0u;
  uint32_t _Compact           = 0u;
  uint32_t _Pad               = 0u;
};
static_assert(sizeof(GBufferPushParams) == 64u, "GBufferPushParams layout check");

struct LightingPushParams
{
  uint64_t _LightsAddr          = 0u;
  uint64_t _CameraAddr          = 0u;
  uint64_t _ShadowMaskAddr      = 0u;
  uint64_t _DiffuseGiAddr       = 0u;
  uint64_t _SpecularReflAddr    = 0u;
  uint32_t _LightCount          = 0u;
  uint32_t _AlbedoMetalTexIdx   = 0u;
  uint32_t _NormalRoughTexIdx   = 0u;
  uint32_t _EmissionViewZTexIdx = 0u;
  uint32_t _DepthTexIdx         = 0u;
  uint32_t _SamplerIdx          = 0u;
  uint32_t _HybridFlags         = 0u;
  uint32_t _MotionDielF0TexIdx  = 0u;
};
static_assert(sizeof(LightingPushParams) == 72u, "LightingPushParams layout check");

struct PostProcessPushParams
{
  uint32_t _HdrTexIdx   = 0u;
  uint32_t _SamplerIdx  = 0u;
  float    _Exposure    = 1.0f;
  uint32_t _ToneMapping = 1u;
  Vec2     _FxaaTexelSize = Vec2(0.0f);
  uint32_t _Velocity = 0u;
  uint32_t _ViewZ = 0u;
  uint32_t _PointSampler = 0u;
  uint32_t _Pairs = 0u;
  Vec2     _OutputSize = Vec2(0.0f);
  float    _Shutter = 0.0f;
  float    _MaxPixels = 0.0f;
};
static_assert(sizeof(PostProcessPushParams) == 56u, "PostProcessPushParams layout check");

struct PackDeferredDlssPushParams
{
  uint64_t _CameraAddr         = 0u;
  uint64_t _SpecularReflAddr   = 0u;
  uint32_t _AlbedoMetalTexIdx  = 0u;
  uint32_t _NormalRoughTexIdx  = 0u;
  uint32_t _MotionDielF0TexIdx = 0u;
  uint32_t _DepthTexIdx        = 0u;
  uint32_t _SamplerIdx         = 0u;
  uint32_t _HasSpecReflBuf     = 0u;
};
static_assert(sizeof(PackDeferredDlssPushParams) == 40u, "PackDeferredDlssPushParams layout check");

struct alignas(16) HybridShadowParamsGpu
{
  Mat4x4   _InvViewProj       = Mat4x4(1.0f);
  uint32_t _Width             = 0u;
  uint32_t _Height            = 0u;
  uint32_t _DepthTexIdx       = 0u;
  uint32_t _NormalRoughTexIdx = 0u;
  uint32_t _SamplerIdx        = 0u;
  uint32_t _LightCount        = 0u;
  uint32_t _FrameIndex        = 0u;
  uint32_t _HalfRes           = 0u;

  float    _CameraPos[3]      = { 0.0f, 0.0f, 3.0f };
  float    _Pad1              = 0.0f;

  uint64_t _VerticesAddr      = 0u;
  uint64_t _IndicesAddr       = 0u;
  uint64_t _LightsAddr        = 0u;
  uint64_t _BvhAddr           = 0u;
  uint64_t _ShadowOutAddr     = 0u;
  uint64_t _Pad2              = 0u;
};
static_assert(sizeof(HybridShadowParamsGpu) == 160u, "HybridShadowParamsGpu layout check");

struct alignas(16) TransparentParamsGpu
{
  uint64_t _VerticesAddr      = 0u;
  uint64_t _IndicesAddr       = 0u;
  uint64_t _InstancesAddr     = 0u;
  uint64_t _MaterialsAddr     = 0u;
  uint64_t _LightsAddr        = 0u;
  uint64_t _CameraAddr        = 0u;
  uint64_t _BvhAddr           = 0u;
  uint32_t _LightCount        = 0u;
  uint32_t _DefaultSamplerIdx = 0u;
};
static_assert(sizeof(TransparentParamsGpu) == 64u, "TransparentParamsGpu layout check");

struct TransparentPushParams
{
  uint64_t _ParamsAddr    = 0u;
  uint32_t _InstanceIndex = 0u;
  uint32_t _HasAccel      = 0u;
};
static_assert(sizeof(TransparentPushParams) == 16u, "TransparentPushParams layout check");

struct alignas(16) HybridGiReflParamsGpu
{
  Mat4x4   _InvViewProj        = Mat4x4(1.0f);
  float    _CameraPos[3]       = { 0.0f, 0.0f, 3.0f };
  uint32_t _Width              = 0u;
  float    _BackgroundColor[3] = { 0.05f, 0.08f, 0.14f };
  uint32_t _Height             = 0u;
  uint32_t _DepthTexIdx        = 0u;
  uint32_t _NormalRoughTexIdx  = 0u;
  uint32_t _SamplerIdx         = 0u;
  uint32_t _LightCount         = 0u;
  uint32_t _FrameIndex         = 0u;
  uint32_t _EnvMapTexIdx       = 0xFFFFFFFFu;
  uint32_t _EnvMapSamplerIdx   = 0u;
  float    _SkyRotationRad     = 0.0f;

  uint64_t _VerticesAddr       = 0u;
  uint64_t _IndicesAddr        = 0u;
  uint64_t _InstancesAddr      = 0u;
  uint64_t _MaterialsAddr      = 0u;
  uint64_t _LightsAddr         = 0u;
  uint64_t _BvhAddr            = 0u;
  uint64_t _DiffuseGiOutAddr    = 0u;
  uint64_t _SpecularReflOutAddr = 0u;
  uint32_t _GiSamplesPerPixel   = 2u;
  uint32_t _DisableReflections  = 0u;
  uint32_t _Pad1                = 0u;
  uint32_t _Pad2                = 0u;
};
static_assert(sizeof(HybridGiReflParamsGpu) == 208u, "HybridGiReflParamsGpu layout check");

struct ParamsAddrPush
{
  uint64_t _ParamsAddr = 0u;
};

struct alignas(16) SunShaftsPushParams
{
  uint32_t _SourceTexIdx     = 0u;
  uint32_t _DepthTexIdx      = 0u;
  uint32_t _LinearSamplerIdx = 0u;
  uint32_t _PointSamplerIdx  = 0u;

  float    _LightScreenUv[2] = { 0.5f, 0.5f };
  float    _Aspect           = 1.0f;
  float    _Intensity        = 0.35f;

  float    _TexelSize[2]     = { 1.0f, 1.0f };
  float    _Decay            = 0.94f;
  float    _Density          = 0.85f;

  float    _LightColor[3]    = { 1.0f, 1.0f, 1.0f };
  float    _Pad0             = 0.0f;
};
static_assert(sizeof(SunShaftsPushParams) == 64u, "SunShaftsPushParams size check");

struct OceanWaterPushParams
{
  uint64_t _ParamsAddr     = 0u;
  uint32_t _CopySrcTexIdx  = 0u;
  uint32_t _CopySamplerIdx = 0u;
};
static_assert(sizeof(OceanWaterPushParams) == 16u, "OceanWaterPushParams layout check");

struct alignas(16) OceanWaterParamsGpu
{
  uint64_t _GridUvsAddr        = 0u;
  uint64_t _LightsAddr         = 0u;
  uint64_t _CameraAddr         = 0u;
  uint32_t _LightCount         = 0u;
  uint32_t _DispTexIdx0        = 0xFFFFFFFFu;

  uint32_t _DispTexIdx1        = 0xFFFFFFFFu;
  uint32_t _NormFoamTexIdx0    = 0xFFFFFFFFu;
  uint32_t _NormFoamTexIdx1    = 0xFFFFFFFFu;
  uint32_t _RepeatSamplerIdx   = 0u;

  uint32_t _SceneColorTexIdx   = 0xFFFFFFFFu;
  uint32_t _DepthTexIdx        = 0xFFFFFFFFu;
  uint32_t _PointSamplerIdx    = 0u;
  uint32_t _EnableRefraction   = 1u;

  float    _WaterCenter[3]     = { 0.0f, 0.0f, 0.0f };
  float    _WaterLevel         = 0.0f;

  float    _WaterSize[2]       = { 100.0f, 100.0f };
  float    _PatchSize0         = 64.0f;
  float    _PatchSize1         = 17.28f;

  float    _ShallowColor[3]    = { 0.14f, 0.48f, 0.52f };
  float    _Choppiness         = 1.1f;

  float    _DeepColor[3]       = { 0.02f, 0.10f, 0.18f };
  float    _Time               = 0.0f;

  float    _Absorption[3]      = { 0.45f, 0.12f, 0.08f };
  float    _Roughness          = 0.06f;

  float    _ScatterColor[3]    = { 0.04f, 0.34f, 0.36f };
  float    _ScatterIntensity   = 0.35f;

  float    _IOR                = 1.333f;
  float    _FoamThreshold      = 0.25f;
  float    _FoamShoreDepth     = 1.20f;
  float    _DepthFade          = 1.50f;

  float    _RefractionStrength = 0.35f;
  float    _Pad0               = 0.0f;
  float    _Pad1               = 0.0f;
  float    _Pad2               = 0.0f;
};
static_assert(sizeof(OceanWaterParamsGpu) == 192u, "OceanWaterParamsGpu layout check");

void ExtractVulkanFrustumPlanes( const Mat4x4 & iViewProj, Vec4 oPlanes[6] )
{
  const Vec4 r0(iViewProj[0][0], iViewProj[1][0], iViewProj[2][0], iViewProj[3][0]);
  const Vec4 r1(iViewProj[0][1], iViewProj[1][1], iViewProj[2][1], iViewProj[3][1]);
  const Vec4 r2(iViewProj[0][2], iViewProj[1][2], iViewProj[2][2], iViewProj[3][2]);
  const Vec4 r3(iViewProj[0][3], iViewProj[1][3], iViewProj[2][3], iViewProj[3][3]);

  oPlanes[0] = r3 + r0; // Left:   x >= -w
  oPlanes[1] = r3 - r0; // Right:  x <=  w
  oPlanes[2] = r3 + r1; // Top:    y >= -w
  oPlanes[3] = r3 - r1; // Bottom: y <=  w
  oPlanes[4] = r2;      // Near:   z >=  0 (Vulkan [0, 1] depth)
  oPlanes[5] = r3 - r2; // Far:    z <=  w

  for ( int i = 0; i < 6; ++i )
  {
    const float len = glm::length(Vec3(oPlanes[i]));
    if ( len > 1e-6f )
      oPlanes[i] /= len;
  }
}

bool IsInstanceInFrustum(
  const GpuInstanceData & iInst,
  const GpuMeshHeader *   iHeader,
  const Vec4              iPlanes[6] )
{
  if ( !iHeader )
    return true;

  Vec3 lMin(iHeader->_BoundsMin[0], iHeader->_BoundsMin[1], iHeader->_BoundsMin[2]);
  Vec3 lMax(iHeader->_BoundsMax[0], iHeader->_BoundsMax[1], iHeader->_BoundsMax[2]);

  if ( ( iInst._Flags & 2u ) != 0u )
  {
    const Vec3 ext = lMax - lMin;
    const float pad = std::max(0.5f, 0.25f * std::max({ ext.x, ext.y, ext.z }));
    lMin -= Vec3(pad);
    lMax += Vec3(pad);
  }

  Vec3 wMin( std::numeric_limits<float>::max());
  Vec3 wMax(-std::numeric_limits<float>::max());
  for ( int c = 0; c < 8; ++c )
  {
    const Vec3 corner(
      ( c & 1 ) ? lMax.x : lMin.x,
      ( c & 2 ) ? lMax.y : lMin.y,
      ( c & 4 ) ? lMax.z : lMin.z);
    const Vec3 wp = Vec3(iInst._WorldMatrix * Vec4(corner, 1.0f));
    wMin = glm::min(wMin, wp);
    wMax = glm::max(wMax, wp);
  }

  for ( int p = 0; p < 6; ++p )
  {
    const Vec4 & pl = iPlanes[p];
    const float px = ( pl.x >= 0.0f ) ? wMax.x : wMin.x;
    const float py = ( pl.y >= 0.0f ) ? wMax.y : wMin.y;
    const float pz = ( pl.z >= 0.0f ) ? wMax.z : wMin.z;
    if ( ( pl.x * px + pl.y * py + pl.z * pz + pl.w ) < 0.0f )
      return false;
  }
  return true;
}

} // namespace

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------

DeferredPipeline::~DeferredPipeline()
{
  Shutdown();
}

bool DeferredPipeline::Initialize(
  Gpu::Device &                iDevice,
  Gpu::SlangCompiler *         iCompiler,
  std::string *                oError,
  Gpu::Format                  iOutputFormat,
  const InitProgressCallback & iProgress,
  bool                         iObjectBlur )
{
  auto report = [&]( float iPct, const char * iMsg ) {
    if ( iProgress )
      iProgress(iPct, iMsg);
  };

  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "DeferredPipeline::Initialize failed: Gpu::Device is not initialized.";
    return false;
  }

  Shutdown();
  _Device       = &iDevice;
  _OutputFormat = iOutputFormat;

  Gpu::SlangCompiler localCompiler;
  Gpu::SlangCompiler * compiler = iCompiler;
  if ( !compiler )
  {
    if ( !localCompiler.Initialize(oError) )
      return false;
    compiler = &localCompiler;
  }

  const std::vector<std::string> searchPaths = { "Shaders/Slang/Core", "Shaders/Slang/Deferred", "Shaders/Slang/Sky" };

  {
    const auto vs = compiler->CompileFile("Shaders/Slang/Deferred/SunShadow.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/Deferred/SunShadow.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "SunShadow.slang compile failed: " + vs._Diagnostics + fs._Diagnostics;
      Shutdown();
      return false;
    }
    Gpu::GraphicsPipelineDesc desc;
    desc._VertexShader = vs.ToShaderBlob();
    desc._FragmentShader = fs.ToShaderBlob();
    desc._DepthFormat = Gpu::Format::D32Float;
    desc._CullMode = Gpu::CullMode::None;
    desc._DepthTestEnable = desc._DepthWriteEnable = true;
    desc._PushConstantSize = sizeof(SunShadowPush);
    desc._DebugName = "Deferred_SunShadow";
    _SunPipeline = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_SunPipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 1. G-Buffer MRT Pipeline
  report(0.0f, "Compiling G-Buffer shaders...");
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/Deferred/GBuffer.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/Deferred/GBuffer.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "DeferredPipeline: GBuffer.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::GraphicsPipelineDesc desc;
    desc._VertexShader     = vs.ToShaderBlob();
    desc._FragmentShader   = fs.ToShaderBlob();
    desc._ColorFormats     = {
      Gpu::Format::RGBA16Float,
      Gpu::Format::RGBA16Float,
      Gpu::Format::RGBA16Float,
      Gpu::Format::RGBA16Float
    };
    desc._DepthFormat      = Gpu::Format::D32Float;
    desc._CullMode         = Gpu::CullMode::None;
    desc._DepthTestEnable  = true;
    desc._DepthWriteEnable = true;
    desc._DepthCompareOp   = Gpu::CompareOp::LessOrEqual;
    desc._PushConstantSize = sizeof(GBufferPushParams);
    desc._UseBindlessSet   = true;
    desc._DebugName        = "Deferred_GBuffer";

    _GBufferPipeline = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_GBufferPipeline.IsValid() )
    {
      Shutdown();
      return false;
    }

    if ( iObjectBlur )
    {
      const auto vsBlur = compiler->CompileFile("Shaders/Slang/Deferred/GBuffer.slang", "VSBlur", Gpu::ShaderStage::Vertex, searchPaths);
      const auto fsBlur = compiler->CompileFile("Shaders/Slang/Deferred/GBuffer.slang", "FSBlur", Gpu::ShaderStage::Fragment, searchPaths);
      if ( !vsBlur._Success || !fsBlur._Success )
      {
        if ( oError )
          *oError = "Object velocity shaders: " + vsBlur._Diagnostics + fsBlur._Diagnostics;
        Shutdown();
        return false;
      }
      desc._VertexShader = vsBlur.ToShaderBlob();
      desc._FragmentShader = fsBlur.ToShaderBlob();
      desc._ColorFormats.push_back(Gpu::Format::RG16Float);
      desc._DebugName = "Deferred_GBufferBlur";
      _BlurGBufferPipeline = _Device->CreateGraphicsPipeline(desc, oError);
      if ( !_BlurGBufferPipeline.IsValid() )
      {
        Shutdown();
        return false;
      }
    }
  }

  // 2. Deferred PBR Lighting Pipeline
  report(0.15f, "Compiling deferred lighting shaders...");
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/Deferred/Lighting.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/Deferred/Lighting.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "DeferredPipeline: Lighting.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::GraphicsPipelineDesc desc;
    desc._VertexShader     = vs.ToShaderBlob();
    desc._FragmentShader   = fs.ToShaderBlob();
    desc._ColorFormats     = { Gpu::Format::RGBA16Float };
    desc._CullMode         = Gpu::CullMode::None;
    desc._DepthTestEnable  = false;
    desc._DepthWriteEnable = false;
    desc._PushConstantSize = sizeof(LightingPushParams);
    desc._UseBindlessSet   = true;
    desc._DebugName        = "Deferred_Lighting";

    _LightingPipeline = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_LightingPipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 3. Forward Transparency & Dielectric Glass Reflection Pipelines (Dual-RT)
  report(0.30f, "Compiling transparency shaders...");
  auto compileTransparentPipe = [&]( bool iHw, Gpu::PipelineHandle & oPipe ) -> bool {
    const std::vector<Gpu::SlangMacro> macros = {
      { "USE_HW_RAY_QUERY", iHw ? "1" : "0" }
    };
    const auto vs = compiler->CompileFile("Shaders/Slang/Deferred/TransparentForward.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths, macros);
    const auto fs = compiler->CompileFile("Shaders/Slang/Deferred/TransparentForward.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths, macros);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "DeferredPipeline: TransparentForward.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      return false;
    }

    Gpu::GraphicsPipelineDesc desc;
    desc._VertexShader     = vs.ToShaderBlob();
    desc._FragmentShader   = fs.ToShaderBlob();
    desc._ColorFormats     = { Gpu::Format::RGBA16Float };
    desc._DepthFormat      = Gpu::Format::D32Float;
    desc._CullMode         = Gpu::CullMode::None;
    desc._DepthTestEnable  = true;
    desc._DepthWriteEnable = false;
    desc._DepthCompareOp   = Gpu::CompareOp::LessOrEqual;
    desc._BlendMode        = Gpu::BlendMode::PremultipliedAlpha;
    desc._PushConstantSize = sizeof(TransparentPushParams);
    desc._UseBindlessSet   = true;
    desc._DebugName        = iHw ? "Deferred_Transparent_HwRT" : "Deferred_Transparent_ComputeBVH";

    oPipe = _Device->CreateGraphicsPipeline(desc, oError);
    return oPipe.IsValid();
  };

  if ( !compileTransparentPipe(false, _TransparentComputePipe) )
  {
    Shutdown();
    return false;
  }

  if ( _Device->GetFeatures()._HasHardwareRayQuery )
  {
    if ( !compileTransparentPipe(true, _TransparentHwPipe) )
    {
      std::cerr << "DeferredPipeline: native ray pipeline unavailable, compute BVH available. "
                << ( oError ? *oError : "" ) << std::endl;
      if ( oError )
        oError->clear();
    }
  }

  // 4. Post-Process Pipeline
  report(0.45f, "Compiling post-process shaders...");
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/Deferred/PostProcess.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/Deferred/PostProcess.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "DeferredPipeline: PostProcess.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::GraphicsPipelineDesc desc;
    desc._VertexShader     = vs.ToShaderBlob();
    desc._FragmentShader   = fs.ToShaderBlob();
    desc._ColorFormats     = { iOutputFormat };
    desc._CullMode         = Gpu::CullMode::None;
    desc._DepthTestEnable  = false;
    desc._DepthWriteEnable = false;
    desc._PushConstantSize = sizeof(PostProcessPushParams);
    desc._UseBindlessSet   = true;
    desc._DebugName        = "Deferred_PostProcess";

    _PostProcessPipeline = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_PostProcessPipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 4b. DLSS Ray Reconstruction Guide Pack Pipeline
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/Deferred/PackDlssGuides.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/Deferred/PackDlssGuides.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "DeferredPipeline: PackDlssGuides.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::GraphicsPipelineDesc desc;
    desc._VertexShader     = vs.ToShaderBlob();
    desc._FragmentShader   = fs.ToShaderBlob();
    desc._ColorFormats     = { Gpu::Format::RGBA16Float, Gpu::Format::RGBA16Float, Gpu::Format::R16Float, Gpu::Format::RG16Float };
    desc._CullMode         = Gpu::CullMode::None;
    desc._DepthTestEnable  = false;
    desc._DepthWriteEnable = false;
    desc._PushConstantSize = sizeof(PackDeferredDlssPushParams);
    desc._UseBindlessSet   = true;
    desc._DebugName        = "Deferred_PackDlssGuides";

    _PackDlssGuidesPipeline = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_PackDlssGuidesPipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 4c. Screen-Space Sun/Moon Shafts (Half-res mask + additive radial blur)
  {
    const std::vector<std::string> postPaths = { "Shaders/Slang/Core", "Shaders/Slang/PostProcess" };
    const auto vs   = compiler->CompileFile("Shaders/Slang/PostProcess/SunShafts.slang", "VSMain",      Gpu::ShaderStage::Vertex,   postPaths);
    const auto fsM  = compiler->CompileFile("Shaders/Slang/PostProcess/SunShafts.slang", "FSMask",      Gpu::ShaderStage::Fragment, postPaths);
    const auto fsC  = compiler->CompileFile("Shaders/Slang/PostProcess/SunShafts.slang", "FSComposite", Gpu::ShaderStage::Fragment, postPaths);
    if ( !vs._Success || !fsM._Success || !fsC._Success )
    {
      if ( oError )
        *oError = "DeferredPipeline: SunShafts.slang compile failed: " + vs._Diagnostics + "\n" + fsM._Diagnostics + "\n" + fsC._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::GraphicsPipelineDesc maskDesc;
    maskDesc._VertexShader     = vs.ToShaderBlob();
    maskDesc._FragmentShader   = fsM.ToShaderBlob();
    maskDesc._ColorFormats     = { Gpu::Format::RGBA16Float };
    maskDesc._CullMode         = Gpu::CullMode::None;
    maskDesc._DepthTestEnable  = false;
    maskDesc._DepthWriteEnable = false;
    maskDesc._BlendMode        = Gpu::BlendMode::None;
    maskDesc._PushConstantSize = sizeof(SunShaftsPushParams);
    maskDesc._UseBindlessSet   = true;
    maskDesc._DebugName        = "Deferred_SunShaftsMask";
    _SunShaftsMaskPipeline = _Device->CreateGraphicsPipeline(maskDesc, oError);

    Gpu::GraphicsPipelineDesc compDesc;
    compDesc._VertexShader     = vs.ToShaderBlob();
    compDesc._FragmentShader   = fsC.ToShaderBlob();
    compDesc._ColorFormats     = { Gpu::Format::RGBA16Float };
    compDesc._CullMode         = Gpu::CullMode::None;
    compDesc._DepthTestEnable  = false;
    compDesc._DepthWriteEnable = false;
    compDesc._BlendMode        = Gpu::BlendMode::Additive;
    compDesc._ColorWriteMask   = 0x07u;
    compDesc._PushConstantSize = sizeof(SunShaftsPushParams);
    compDesc._UseBindlessSet   = true;
    compDesc._DebugName        = "Deferred_SunShaftsComposite";
    _SunShaftsCompositePipeline = _Device->CreateGraphicsPipeline(compDesc, oError);

    if ( !_SunShaftsMaskPipeline.IsValid() || !_SunShaftsCompositePipeline.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 4. Dual-RT Hybrid Compute Pipelines (Shadows + GI/Reflections) + NrdDenoiser
  report(0.55f, "Compiling hybrid ray tracing shaders...");
  auto compileRtCompute = [&]( const char * iFile, bool iHw, Gpu::PipelineHandle & oPipe ) -> bool {
    const auto res = compiler->CompileFile(
      iFile,
      "CSMain",
      Gpu::ShaderStage::Compute,
      searchPaths,
      { { "USE_HW_RAY_QUERY", iHw ? "1" : "0" } });
    if ( !res._Success )
    {
      if ( oError ) *oError = std::string("DeferredPipeline: ") + iFile + " failed: " + res._Diagnostics;
      return false;
    }
    Gpu::ComputePipelineDesc desc;
    desc._Shader           = res.ToShaderBlob();
    desc._PushConstantSize = sizeof(ParamsAddrPush);
    desc._UseBindlessSet   = true;
    oPipe = _Device->CreateComputePipeline(desc, oError);
    return oPipe.IsValid();
  };

  if ( !compileRtCompute("Shaders/Slang/Deferred/HybridRTShadows.slang", false, _RtShadowComputePipe)
    || !compileRtCompute("Shaders/Slang/Deferred/HybridRTReflectionsGI.slang", false, _RtGiReflComputePipe) )
  {
    Shutdown();
    return false;
  }

  if ( _Device->GetFeatures()._HasHardwareRayQuery )
  {
    if ( !compileRtCompute("Shaders/Slang/Deferred/HybridRTShadows.slang", true, _RtShadowHwPipe)
      || !compileRtCompute("Shaders/Slang/Deferred/HybridRTReflectionsGI.slang", true, _RtGiReflHwPipe) )
    {
      std::cerr << "DeferredPipeline: native ray pipeline unavailable, compute BVH available. "
                << ( oError ? *oError : "" ) << std::endl;
      if ( oError )
        oError->clear();
    }
  }

  report(0.75f, "Compiling denoiser shaders...");
  if ( !_Denoiser.Initialize(*_Device, compiler, oError) )
  {
    Shutdown();
    return false;
  }

  // Parameter BDA buffers & nearest clamp sampler
  auto makeCpuBuffer = [&]( uint64_t iSize ) {
    Gpu::BufferDesc d;
    d._Size        = iSize;
    d._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
    d._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
    return _Device->CreateBuffer(d);
  };

  for ( uint32_t i = 0u; i < kParamRingSize; ++i )
  {
    _CameraBuffers[i]            = makeCpuBuffer(sizeof(DeferredCameraGpu));
    _BvhAddrBuffers[i]           = makeCpuBuffer(sizeof(GpuComputeBvhAddresses));
    _ShadowParamsBuffers[i]      = makeCpuBuffer(sizeof(HybridShadowParamsGpu));
    _GiReflParamsBuffers[i]      = makeCpuBuffer(sizeof(HybridGiReflParamsGpu));
    _TransparentParamsBuffers[i] = makeCpuBuffer(sizeof(TransparentParamsGpu));
  }
  _ParamRingIndex = 0u;

  // 5b. Ocean Water Copy + Displaced Grid Pipelines
  report(0.88f, "Compiling ocean water shaders...");
  {
    const auto copyVs = compiler->CompileFile("Shaders/Slang/Deferred/OceanWater.slang", "CopyVSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto copyFs = compiler->CompileFile("Shaders/Slang/Deferred/OceanWater.slang", "CopyFSMain", Gpu::ShaderStage::Fragment, searchPaths);
    const auto oceanVs = compiler->CompileFile("Shaders/Slang/Deferred/OceanWater.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto oceanFs = compiler->CompileFile("Shaders/Slang/Deferred/OceanWater.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( copyVs._Success && copyFs._Success && oceanVs._Success && oceanFs._Success )
    {
      Gpu::GraphicsPipelineDesc copyDesc;
      copyDesc._VertexShader     = copyVs.ToShaderBlob();
      copyDesc._FragmentShader   = copyFs.ToShaderBlob();
      copyDesc._ColorFormats     = { Gpu::Format::RGBA16Float };
      copyDesc._CullMode         = Gpu::CullMode::None;
      copyDesc._DepthTestEnable  = false;
      copyDesc._DepthWriteEnable = false;
      copyDesc._PushConstantSize = sizeof(OceanWaterPushParams);
      copyDesc._UseBindlessSet   = true;
      copyDesc._DebugName        = "Deferred_OceanCopy";
      _OceanCopyPipeline = _Device->CreateGraphicsPipeline(copyDesc, oError);

      Gpu::GraphicsPipelineDesc oceanDesc;
      oceanDesc._VertexShader     = oceanVs.ToShaderBlob();
      oceanDesc._FragmentShader   = oceanFs.ToShaderBlob();
      oceanDesc._ColorFormats     = { Gpu::Format::RGBA16Float };
      oceanDesc._CullMode         = Gpu::CullMode::None;
      oceanDesc._DepthTestEnable  = false;
      oceanDesc._DepthWriteEnable = false;
      oceanDesc._BlendMode        = Gpu::BlendMode::PremultipliedAlpha;
      oceanDesc._PushConstantSize = sizeof(OceanWaterPushParams);
      oceanDesc._UseBindlessSet   = true;
      oceanDesc._DebugName        = "Deferred_OceanWater";
      _OceanWaterPipeline = _Device->CreateGraphicsPipeline(oceanDesc, oError);
    }

    Gpu::BufferDesc obd;
    obd._Size        = sizeof(OceanWaterParamsGpu);
    obd._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
    obd._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
    obd._DebugName   = "Deferred_OceanParams";
    for ( uint32_t i = 0u; i < kParamRingSize; ++i )
      _OceanParamsBuffers[i] = _Device->CreateBuffer(obd);
  }

  Gpu::SamplerDesc sampDesc;
  sampDesc._MinFilter = Gpu::FilterMode::Nearest;
  sampDesc._MagFilter = Gpu::FilterMode::Nearest;
  sampDesc._MipFilter = Gpu::FilterMode::Nearest;
  sampDesc._AddressU  = Gpu::AddressMode::ClampToEdge;
  sampDesc._AddressV  = Gpu::AddressMode::ClampToEdge;
  sampDesc._AddressW  = Gpu::AddressMode::ClampToEdge;
  _PointSampler = _Device->CreateSampler(sampDesc);

  bool cameraBufsValid = true;
  for ( uint32_t i = 0u; i < kParamRingSize; ++i )
    cameraBufsValid = cameraBufsValid && _CameraBuffers[i].IsValid();

  if ( !cameraBufsValid || !_PointSampler.IsValid() )
  {
    Shutdown();
    return false;
  }

  _Initialized = true;
  return true;
}

void DeferredPipeline::Shutdown()
{
  _Denoiser.Shutdown();

  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();
    if ( _StaticSunMap.IsValid() )              _Device->DestroyTexture(_StaticSunMap);
    if ( _SunPipeline.IsValid() )               _Device->DestroyPipeline(_SunPipeline);
    if ( _BlurGBufferPipeline.IsValid() )        _Device->DestroyPipeline(_BlurGBufferPipeline);
    if ( _GBufferPipeline.IsValid() )            _Device->DestroyPipeline(_GBufferPipeline);
    if ( _LightingPipeline.IsValid() )           _Device->DestroyPipeline(_LightingPipeline);
    if ( _TransparentComputePipe.IsValid() )     _Device->DestroyPipeline(_TransparentComputePipe);
    if ( _TransparentHwPipe.IsValid() )          _Device->DestroyPipeline(_TransparentHwPipe);
    if ( _OceanCopyPipeline.IsValid() )          _Device->DestroyPipeline(_OceanCopyPipeline);
    if ( _OceanWaterPipeline.IsValid() )         _Device->DestroyPipeline(_OceanWaterPipeline);
    if ( _PackDlssGuidesPipeline.IsValid() )     _Device->DestroyPipeline(_PackDlssGuidesPipeline);
    if ( _SunShaftsMaskPipeline.IsValid() )      _Device->DestroyPipeline(_SunShaftsMaskPipeline);
    if ( _SunShaftsCompositePipeline.IsValid() ) _Device->DestroyPipeline(_SunShaftsCompositePipeline);
    if ( _PostProcessPipeline.IsValid() )        _Device->DestroyPipeline(_PostProcessPipeline);
    if ( _RtShadowComputePipe.IsValid() )        _Device->DestroyPipeline(_RtShadowComputePipe);
    if ( _RtShadowHwPipe.IsValid() )             _Device->DestroyPipeline(_RtShadowHwPipe);
    if ( _RtGiReflComputePipe.IsValid() )        _Device->DestroyPipeline(_RtGiReflComputePipe);
    if ( _RtGiReflHwPipe.IsValid() )             _Device->DestroyPipeline(_RtGiReflHwPipe);
    for ( uint32_t i = 0u; i < kParamRingSize; ++i )
    {
      if ( _CameraBuffers[i].IsValid() )            _Device->DestroyBuffer(_CameraBuffers[i]);
      if ( _BvhAddrBuffers[i].IsValid() )           _Device->DestroyBuffer(_BvhAddrBuffers[i]);
      if ( _ShadowParamsBuffers[i].IsValid() )      _Device->DestroyBuffer(_ShadowParamsBuffers[i]);
      if ( _GiReflParamsBuffers[i].IsValid() )      _Device->DestroyBuffer(_GiReflParamsBuffers[i]);
      if ( _TransparentParamsBuffers[i].IsValid() ) _Device->DestroyBuffer(_TransparentParamsBuffers[i]);
      if ( _OceanParamsBuffers[i].IsValid() )       _Device->DestroyBuffer(_OceanParamsBuffers[i]);
    }
    if ( _ShadowRawBuffer.IsValid() )            _Device->DestroyBuffer(_ShadowRawBuffer);
    if ( _ShadowDenoisedBuffer.IsValid() )       _Device->DestroyBuffer(_ShadowDenoisedBuffer);
    if ( _DiffuseGiRawBuffer.IsValid() )         _Device->DestroyBuffer(_DiffuseGiRawBuffer);
    if ( _DiffuseGiDenoisedBuffer.IsValid() )    _Device->DestroyBuffer(_DiffuseGiDenoisedBuffer);
    if ( _SpecularReflRawBuffer.IsValid() )      _Device->DestroyBuffer(_SpecularReflRawBuffer);
    if ( _SpecularReflDenoisedBuffer.IsValid() ) _Device->DestroyBuffer(_SpecularReflDenoisedBuffer);
    if ( _PointSampler.IsValid() )               _Device->DestroySampler(_PointSampler);
  }

  _StaticSunMap = Gpu::TextureHandle::Invalid();
  _SunPipeline = Gpu::PipelineHandle::Invalid();
  _StaticCasters.clear();
  _CasterMotionFrames.clear();
  _GBufferPipeline            = Gpu::PipelineHandle::Invalid();
  _BlurGBufferPipeline        = Gpu::PipelineHandle::Invalid();
  _LightingPipeline           = Gpu::PipelineHandle::Invalid();
  _TransparentComputePipe     = Gpu::PipelineHandle::Invalid();
  _TransparentHwPipe          = Gpu::PipelineHandle::Invalid();
  _OceanCopyPipeline          = Gpu::PipelineHandle::Invalid();
  _OceanWaterPipeline         = Gpu::PipelineHandle::Invalid();
  _PackDlssGuidesPipeline     = Gpu::PipelineHandle::Invalid();
  _SunShaftsMaskPipeline      = Gpu::PipelineHandle::Invalid();
  _SunShaftsCompositePipeline = Gpu::PipelineHandle::Invalid();
  _PostProcessPipeline        = Gpu::PipelineHandle::Invalid();
  _RtShadowComputePipe        = Gpu::PipelineHandle::Invalid();
  _RtShadowHwPipe             = Gpu::PipelineHandle::Invalid();
  _RtGiReflComputePipe        = Gpu::PipelineHandle::Invalid();
  _RtGiReflHwPipe             = Gpu::PipelineHandle::Invalid();
  for ( uint32_t i = 0u; i < kParamRingSize; ++i )
  {
    _CameraBuffers[i]            = Gpu::BufferHandle::Invalid();
    _BvhAddrBuffers[i]           = Gpu::BufferHandle::Invalid();
    _ShadowParamsBuffers[i]      = Gpu::BufferHandle::Invalid();
    _GiReflParamsBuffers[i]      = Gpu::BufferHandle::Invalid();
    _TransparentParamsBuffers[i] = Gpu::BufferHandle::Invalid();
    _OceanParamsBuffers[i]       = Gpu::BufferHandle::Invalid();
  }
  _ParamRingIndex              = 0u;
  _ShadowRawBuffer            = Gpu::BufferHandle::Invalid();
  _ShadowDenoisedBuffer       = Gpu::BufferHandle::Invalid();
  _DiffuseGiRawBuffer         = Gpu::BufferHandle::Invalid();
  _DiffuseGiDenoisedBuffer    = Gpu::BufferHandle::Invalid();
  _SpecularReflRawBuffer      = Gpu::BufferHandle::Invalid();
  _SpecularReflDenoisedBuffer = Gpu::BufferHandle::Invalid();
  _PointSampler               = Gpu::SamplerHandle::Invalid();
  _HybridWidth                = 0u;
  _HybridHeight               = 0u;
  _Device                     = nullptr;
  _Initialized                = false;
}

// ----------------------------------------------------------------------------
// Sun depth maps share a light-space origin. Snap it in 128-texel increments
// so ordinary camera motion doesn't invalidate the architecture cache.
bool DeferredPipeline::RecordSunShadows( Gpu::RenderGraph & ioGraph, GpuScene & iScene, const Vec3 & iCameraPos,
                                         bool iInvalidate, Gpu::TextureHandle & oDynamicMap )
{
  const auto & lights = iScene.GetCpuLights();
  if ( !_SunPipeline.IsValid() || lights.empty() || lights[0]._Type != 2u )
    return false;

  const auto & pos = lights[0]._Position;
  Vec3 sun(pos[0], pos[1], pos[2]);
  sun = glm::dot(sun, sun) > 1e-8f ? glm::normalize(sun) : Vec3(0, 1, 0);
  const Vec3 up = std::abs(sun.y) > 0.99f ? Vec3(0, 0, 1) : Vec3(0, 1, 0);
  const Vec3 center = glm::round(iCameraPos / 12.0f) * 12.0f;
  const Mat4x4 view = glm::lookAtRH(center + sun * 192.0f, center, up);
  Mat4x4 proj = glm::orthoRH_ZO(-96.0f, 96.0f, -96.0f, 96.0f, 0.0f, 384.0f);
  proj[1][1] *= -1.0f;
  const Mat4x4 staticVP = proj * view;
  proj[0][0] *= 2.0f;
  proj[1][1] *= 2.0f;
  const Mat4x4 dynamicVP = proj * view;

  constexpr uint32_t staticSize = 2048u;
  constexpr uint32_t dynamicSize = 1024u;
  Gpu::TextureDesc desc;
  desc._Format = Gpu::Format::D32Float;
  desc._Usage = Gpu::TextureUsage::DepthStencilAttachment | Gpu::TextureUsage::Sampled;
  const bool first = !_StaticSunMap.IsValid();
  desc._Width = desc._Height = dynamicSize;
  desc._DebugName = "DynamicSunMap";
  oDynamicMap = ioGraph.CreateTransientTexture(*_Device, "DynamicSunMap", desc);
  if ( !oDynamicMap.IsValid() )
    return false;
  if ( first )
  {
    desc._Width = desc._Height = staticSize;
    desc._DebugName = "StaticSunMap";
    _StaticSunMap = _Device->CreateTexture(desc);
  }
  if ( !_StaticSunMap.IsValid() )
    return false;
  ioGraph.ImportTexture("StaticSunMap", _StaticSunMap,
                        first ? Gpu::ResourceState::Undefined : Gpu::ResourceState::ShaderRead);

  Vec4 staticPlanes[6], dynamicPlanes[6];
  ExtractVulkanFrustumPlanes(staticVP, staticPlanes);
  ExtractVulkanFrustumPlanes(dynamicVP, dynamicPlanes);
  const auto & instances = iScene.GetCpuInstances();
  const auto & meshes = iScene.GetCpuMeshHeaders();
  if ( iInvalidate )
    _CasterMotionFrames.clear();
  _CasterMotionFrames.resize(instances.size(), 0u);
  std::vector<SunCaster> fixed, moving;
  fixed.reserve(_StaticCasters.size());
  for ( uint32_t i = 0u; i < instances.size(); ++i )
  {
    const auto & inst = instances[i];
    if ( !inst._Visible || !inst._IndexCount || !( inst._Flags & 1u ) || !( inst._RayTraceMask & 1u ) )
      continue;
    // A render frame can fall between simulation ticks. Keep recently moving
    // rigid objects out of the static cache until they have settled.
    uint8_t & motion = _CasterMotionFrames[i];
    if ( inst._WorldMatrix != inst._PrevWorldMatrix )
      motion = 30u;
    else if ( motion )
      --motion;
    const bool dynamic = ( inst._Flags & 2u ) || motion;
    const auto * mesh = inst._MeshIndex < meshes.size() ? &meshes[inst._MeshIndex] : nullptr;
    if ( !IsInstanceInFrustum(inst, mesh, dynamic ? dynamicPlanes : staticPlanes) )
      continue;
    auto & list = dynamic ? moving : fixed;
    list.push_back({ inst._WorldMatrix, i, inst._VertexOffset, inst._IndexOffset, inst._IndexCount });
  }

  const auto pipe = _SunPipeline;
  const auto indexBuffer = iScene.GetIndexBuffer();
  const auto & addr = iScene.GetAddresses();
  auto record = [&]( const char * iName, Gpu::TextureHandle iMap, uint32_t iSize,
                     const Mat4x4 & iVP, const std::vector<SunCaster> & iCasters ) {
    SunShadowPush params;
    params._LightViewProj = iVP;
    params._VerticesAddr = addr._VerticesAddr;
    params._InstancesAddr = addr._InstancesAddr;
    ioGraph.AddGraphicsPass(iName, { Gpu::PassResourceAccess::WriteTexture(iMap, Gpu::ResourceState::DepthStencilWrite) },
      [pipe, indexBuffer, iMap, iSize, params, iCasters]( Gpu::CommandList & ioCmd ) {
        Gpu::RenderPassDepthAttachment depth;
        depth._Texture = iMap;
        ioCmd.BeginRendering(iSize, iSize, {}, &depth);
        ioCmd.SetViewport(0, 0, float(iSize), float(iSize));
        ioCmd.SetScissor(0, 0, iSize, iSize);
        if ( indexBuffer.IsValid() && !iCasters.empty() )
        {
          ioCmd.BindPipeline(pipe);
          ioCmd.BindBindlessSet(pipe, 0u);
          ioCmd.BindIndexBuffer(indexBuffer, false, 0u);
          SunShadowPush push = params;
          for ( const auto & caster : iCasters )
          {
            push._InstanceIndex = caster._Instance;
            ioCmd.PushConstants(pipe, &push, sizeof(push));
            ioCmd.DrawIndexed(caster._IndexCount, 1u, caster._IndexOffset, 0, 0u);
          }
        }
        ioCmd.EndRendering();
      });
  };

  if ( first || iInvalidate || staticVP != _SunViewProj || fixed != _StaticCasters )
  {
    record("Sun_Static", _StaticSunMap, staticSize, staticVP, fixed);
    _StaticCasters = std::move(fixed);
    _SunViewProj = staticVP;
  }
  record("Sun_Dynamic", oDynamicMap, dynamicSize, dynamicVP, moving);
  return true;
}

bool DeferredPipeline::EnsureHybridBuffers( uint32_t iWidth, uint32_t iHeight )
{
  if ( ( _HybridWidth == iWidth ) && ( _HybridHeight == iHeight ) && _ShadowRawBuffer.IsValid() )
    return true;

  if ( _ShadowRawBuffer.IsValid() || _ShadowDenoisedBuffer.IsValid()
    || _DiffuseGiRawBuffer.IsValid() || _DiffuseGiDenoisedBuffer.IsValid()
    || _SpecularReflRawBuffer.IsValid() || _SpecularReflDenoisedBuffer.IsValid() )
  {
    _Device->WaitIdle();
  }

  if ( _ShadowRawBuffer.IsValid() )            _Device->DestroyBuffer(_ShadowRawBuffer);
  if ( _ShadowDenoisedBuffer.IsValid() )       _Device->DestroyBuffer(_ShadowDenoisedBuffer);
  if ( _DiffuseGiRawBuffer.IsValid() )         _Device->DestroyBuffer(_DiffuseGiRawBuffer);
  if ( _DiffuseGiDenoisedBuffer.IsValid() )    _Device->DestroyBuffer(_DiffuseGiDenoisedBuffer);
  if ( _SpecularReflRawBuffer.IsValid() )      _Device->DestroyBuffer(_SpecularReflRawBuffer);
  if ( _SpecularReflDenoisedBuffer.IsValid() ) _Device->DestroyBuffer(_SpecularReflDenoisedBuffer);

  const uint64_t pixels = static_cast<uint64_t>(iWidth) * static_cast<uint64_t>(iHeight);
  auto makeGpuBuf = [&]( uint64_t iBytes ) {
    Gpu::BufferDesc d;
    d._Size        = iBytes;
    d._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress;
    d._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
    return _Device->CreateBuffer(d);
  };

  _ShadowRawBuffer            = makeGpuBuf(pixels * sizeof(float));
  _ShadowDenoisedBuffer       = makeGpuBuf(pixels * sizeof(float));
  _DiffuseGiRawBuffer         = makeGpuBuf(pixels * sizeof(float) * 4u);
  _DiffuseGiDenoisedBuffer    = makeGpuBuf(pixels * sizeof(float) * 4u);
  _SpecularReflRawBuffer      = makeGpuBuf(pixels * sizeof(float) * 4u);
  _SpecularReflDenoisedBuffer = makeGpuBuf(pixels * sizeof(float) * 4u);

  _HybridWidth  = iWidth;
  _HybridHeight = iHeight;
  return _ShadowRawBuffer.IsValid() && _DiffuseGiRawBuffer.IsValid();
}

// ----------------------------------------------------------------------------
// Frame Recording
// ----------------------------------------------------------------------------

void DeferredPipeline::RecordFrame(
  Gpu::RenderGraph &             ioGraph,
  GpuScene &                     iScene,
  const DeferredCameraData &     iCamera,
  uint32_t                       iWidth,
  uint32_t                       iHeight,
  Gpu::TextureHandle             iFinalOutput,
  const GpuAccelStruct *         iAccel,
  const DeferredHybridSettings * iHybrid,
  uint32_t                       iOutputWidth,
  uint32_t                       iOutputHeight,
  DlssUpscaler *                 iDlss,
  DlssMode                       iDlssMode,
  bool                           iDlssReset,
  OceanSimulation *              iOcean,
  bool                           iUseDlssRr,
  SkyAtmosphere *                iSky,
  DecalSystem *                  iDecals,
  ParticleSystem *               iParticles )
{
  if ( !_Initialized || !_Device || !iFinalOutput.IsValid() || ( iWidth == 0u ) || ( iHeight == 0u ) )
    return;

  const SkyAtmosphereGpuInfo skyInfo = ( iSky && iSky->IsActive() ) ? iSky->GetGpuInfo() : SkyAtmosphereGpuInfo{};
  const bool useSkyAtmo = skyInfo._Active;

  const uint32_t ringSlot = _ParamRingIndex;
  _ParamRingIndex = ( _ParamRingIndex + 1u ) % kParamRingSize;

  const Gpu::BufferHandle cameraBuf            = _CameraBuffers[ringSlot];
  const Gpu::BufferHandle bvhAddrBuf           = _BvhAddrBuffers[ringSlot];
  const Gpu::BufferHandle shadowParamsBuf      = _ShadowParamsBuffers[ringSlot];
  const Gpu::BufferHandle giReflParamsBuf      = _GiReflParamsBuffers[ringSlot];
  const Gpu::BufferHandle transparentParamsBuf = _TransparentParamsBuffers[ringSlot];
  const Gpu::BufferHandle oceanParamsBuf       = _OceanParamsBuffers[ringSlot];

  const GpuSceneAddresses & addr = iScene.GetAddresses();

  DeferredCameraGpu camGpu;
  camGpu._ViewProj           = iCamera._ViewProj;
  camGpu._InvViewProj        = iCamera._InvViewProj;
  camGpu._PrevViewProj       = iCamera._PrevViewProj;
  camGpu._CameraPos[0]       = iCamera._CameraPos.x;
  camGpu._CameraPos[1]       = iCamera._CameraPos.y;
  camGpu._CameraPos[2]       = iCamera._CameraPos.z;
  camGpu._Near               = iCamera._Near;
  camGpu._BackgroundColor[0] = iCamera._BackgroundColor.x;
  camGpu._BackgroundColor[1] = iCamera._BackgroundColor.y;
  camGpu._BackgroundColor[2] = iCamera._BackgroundColor.z;
  camGpu._Far                = iCamera._Far;
  camGpu._Exposure           = iCamera._Exposure;
  camGpu._ToneMapping        = iCamera._ToneMapping ? 1u : 0u;
  camGpu._Width              = iWidth;
  camGpu._Height             = iHeight;
  camGpu._EnvMapTexIdx       = useSkyAtmo ? skyInfo._SkyLightEnvTexIdx : ( iCamera._EnableSkybox ? addr._EnvMapTexIdx : 0xFFFFFFFFu );
  camGpu._EnvMapSamplerIdx   = useSkyAtmo ? skyInfo._EnvSamplerIdx : addr._DefaultSamplerIdx;
  camGpu._SkyRotationRad     = useSkyAtmo ? 0.0f : iCamera._SkyRotationRadians;
  camGpu._ShowLights         = iCamera._ShowLights ? 1u : 0u;
  const bool hasUnjittered   = ( iCamera._UnjitteredViewProj != Mat4x4(1.0f) );
  camGpu._UnjitteredViewProj = hasUnjittered ? iCamera._UnjitteredViewProj : iCamera._ViewProj;
  camGpu._SkyParamsAddr      = useSkyAtmo ? skyInfo._ParamsBufAddr : 0u;
  iScene.RecordSkinningPasses(ioGraph);
  Gpu::TextureHandle dynamicSunMap;
  const bool rasterSun = iHybrid && iHybrid->_RasterSunShadows && !iHybrid->_EnableRtShadows
    && RecordSunShadows(ioGraph, iScene, iCamera._CameraPos, iHybrid->_InvalidateSunCache, dynamicSunMap);
  if ( rasterSun )
  {
    camGpu._SunViewProj = _SunViewProj;
    camGpu._StaticSunMap = _Device->GetBindlessTextureIndex(_StaticSunMap);
    camGpu._DynamicSunMap = _Device->GetBindlessTextureIndex(dynamicSunMap);
  }
  _Device->UploadBuffer(cameraBuf, &camGpu, sizeof(camGpu));

  // Locate active ocean surface & record GPU FFT update when available
  const RTRT::WaterSurface * activeWater = nullptr;
  for ( const RTRT::WaterSurface & ws : iScene.GetWaterSurfaces() )
  {
    if ( ws._Enabled )
    {
      activeWater = &ws;
      break;
    }
  }
  const bool useOceanPass = ( activeWater != nullptr )
    && ( iOcean != nullptr )
    && iOcean->IsInitialized()
    && _OceanCopyPipeline.IsValid()
    && _OceanWaterPipeline.IsValid()
    && oceanParamsBuf.IsValid()
    && iOcean->RecordUpdate(ioGraph, *activeWater);

  auto makeTargetDesc = [&]( Gpu::Format iFmt, Gpu::TextureUsage iUsage, const char * iName ) {
    Gpu::TextureDesc d;
    d._Width     = iWidth;
    d._Height    = iHeight;
    d._Format    = iFmt;
    d._Usage     = iUsage | Gpu::TextureUsage::Sampled;
    d._DebugName = iName;
    return d;
  };

  const Gpu::TextureHandle rtAlbedoMetal   = ioGraph.CreateTransientTexture(*_Device, "GBufferAlbedoMetal",   makeTargetDesc(Gpu::Format::RGBA16Float, Gpu::TextureUsage::ColorAttachment,        "GBufferAlbedoMetal"));
  const Gpu::TextureHandle rtNormalRough   = ioGraph.CreateTransientTexture(*_Device, "GBufferNormalRough",   makeTargetDesc(Gpu::Format::RGBA16Float, Gpu::TextureUsage::ColorAttachment,        "GBufferNormalRough"));
  const Gpu::TextureHandle rtEmissionViewZ = ioGraph.CreateTransientTexture(*_Device, "GBufferEmissionViewZ", makeTargetDesc(Gpu::Format::RGBA16Float, Gpu::TextureUsage::ColorAttachment,        "GBufferEmissionViewZ"));
  const Gpu::TextureHandle rtMotion        = ioGraph.CreateTransientTexture(*_Device, "GBufferMotion",        makeTargetDesc(Gpu::Format::RGBA16Float, Gpu::TextureUsage::ColorAttachment,        "GBufferMotion"));
  const Gpu::TextureHandle rtDepth         = ioGraph.CreateTransientTexture(*_Device, "GBufferDepth",         makeTargetDesc(Gpu::Format::D32Float,    Gpu::TextureUsage::DepthStencilAttachment, "GBufferDepth"));
  const Gpu::TextureHandle rtHdr           = ioGraph.CreateTransientTexture(*_Device, "DeferredHDR",          makeTargetDesc(Gpu::Format::RGBA16Float, Gpu::TextureUsage::ColorAttachment,        "DeferredHDR"));

  _LastDepthTexture = rtDepth;
  _LastRenderWidth  = iWidth;
  _LastRenderHeight = iHeight;

  const uint64_t cameraAddr      = _Device->GetBufferDeviceAddress(cameraBuf);
  const uint32_t pointSamplerIdx = _Device->GetBindlessSamplerIndex(_PointSampler);

  const std::vector<GpuInstanceData> & cpuInstances = iScene.GetCpuInstances();
  const std::vector<GpuMaterialData> & cpuMaterials = iScene.GetCpuMaterials();
  const std::vector<GpuMeshHeader> &   cpuHeaders   = iScene.GetCpuMeshHeaders();

  // Partition G-Buffer instances (opaque + alpha-mask + opaque texels of non-transmissive BLEND)
  // and back-to-front sorted transparent / transmissive instances (inst._Flags & 4u),
  // applying 6-plane Gribb-Hartmann frustum culling against transformed mesh AABBs.
  Vec4 frustumPlanes[6];
  ExtractVulkanFrustumPlanes(iCamera._ViewProj, frustumPlanes);

  _LastVisibleInstanceCount = 0u;
  _LastCulledInstanceCount  = 0u;

  std::vector<uint32_t> gbufferInstances;
  std::vector<uint32_t> transparentOrder;
  {
    const bool nearFirst = iHybrid && iHybrid->_NearFirstGBuffer;
    std::vector<float> distanceSq;
    if ( nearFirst )
      distanceSq.resize(cpuInstances.size());
    gbufferInstances.reserve(cpuInstances.size());
    std::vector<std::pair<float, uint32_t>> transparentDistIdx;
    for ( uint32_t idx = 0u; idx < static_cast<uint32_t>(cpuInstances.size()); ++idx )
    {
      const GpuInstanceData & inst = cpuInstances[idx];
      if ( ( inst._Visible == 0u ) || ( inst._IndexCount == 0u ) )
        continue;
      if ( useOceanPass && ( ( inst._Flags & 8u ) != 0u ) )
        continue;

      const GpuMeshHeader * mhPtr = ( inst._MeshIndex < cpuHeaders.size() )
        ? &cpuHeaders[inst._MeshIndex]
        : nullptr;
      if ( _EnableFrustumCulling && !IsInstanceInFrustum(inst, mhPtr, frustumPlanes) )
      {
        ++_LastCulledInstanceCount;
        continue;
      }
      ++_LastVisibleInstanceCount;

      const bool isTransparent = ( ( inst._Flags & 4u ) != 0u );
      float distSq = 0.0f;
      if ( isTransparent || nearFirst )
      {
        Vec3 localCenter(0.0f);
        if ( mhPtr )
        {
          const auto & mh = *mhPtr;
          localCenter = 0.5f * (Vec3(mh._BoundsMin[0], mh._BoundsMin[1], mh._BoundsMin[2])
                              + Vec3(mh._BoundsMax[0], mh._BoundsMax[1], mh._BoundsMax[2]));
        }
        const Vec3 toCam = Vec3(inst._WorldMatrix * Vec4(localCenter, 1.0f)) - iCamera._CameraPos;
        distSq = glm::dot(toCam, toCam);
        if ( nearFirst )
          distanceSq[idx] = distSq;
      }
      if ( !isTransparent )
      {
        gbufferInstances.push_back(idx);
        continue;
      }

      // Non-transmissive AlphaMode::Blend materials with opaque factor (e.g. glTF atlases
      // tagged BLEND that are mostly opaque) write their opaque texels (alpha >= 0.99) to
      // the G-Buffer + Z-buffer for exact per-pixel depth ordering, while TransparentForward
      // blends only the remaining semi-transparent texels (alpha < 0.99).
      if ( inst._MaterialIndex < cpuMaterials.size() )
      {
        const GpuMaterialData & mat = cpuMaterials[inst._MaterialIndex];
        if ( ( mat._AlphaMode == 1u ) && ( mat._Opacity >= 0.99f ) && ( mat._SpecTrans <= 0.01f ) )
          gbufferInstances.push_back(idx);
      }

      transparentDistIdx.emplace_back(distSq, idx);
    }

    if ( nearFirst )
      std::stable_sort(gbufferInstances.begin(), gbufferInstances.end(),
        [&]( uint32_t iA, uint32_t iB ) { return distanceSq[iA] < distanceSq[iB]; });

    std::sort(transparentDistIdx.begin(), transparentDistIdx.end(),
      []( const auto & iA, const auto & iB ) { return iA.first > iB.first; });

    transparentOrder.reserve(transparentDistIdx.size());
    for ( const auto & item : transparentDistIdx )
      transparentOrder.push_back(item.second);
  }

  Gpu::TextureHandle velocity;
  if ( _BlurGBufferPipeline.IsValid() && iCamera._BlurPairs && iCamera._MotionDeltaSeconds > 0.0f )
    velocity = ioGraph.CreateTransientTexture(*_Device, "ObjectVelocity",
      makeTargetDesc(Gpu::Format::RG16Float, Gpu::TextureUsage::ColorAttachment, "ObjectVelocity"));

  // Pass 1: Opaque G-Buffer MRT (+ opaque texels of non-transmissive AlphaMode::Blend)
  {
    const std::vector<GpuInstanceData> instances = cpuInstances;
    const Gpu::BufferHandle indexBuffer          = iScene.GetIndexBuffer();
    const auto pipe = velocity.IsValid() ? _BlurGBufferPipeline : _GBufferPipeline;
    std::vector<Gpu::PassResourceAccess> accesses = {
      Gpu::PassResourceAccess::WriteTexture(rtAlbedoMetal,   Gpu::ResourceState::ColorAttachment),
      Gpu::PassResourceAccess::WriteTexture(rtNormalRough,   Gpu::ResourceState::ColorAttachment),
      Gpu::PassResourceAccess::WriteTexture(rtEmissionViewZ, Gpu::ResourceState::ColorAttachment),
      Gpu::PassResourceAccess::WriteTexture(rtMotion,        Gpu::ResourceState::ColorAttachment),
      Gpu::PassResourceAccess::WriteTexture(rtDepth,         Gpu::ResourceState::DepthStencilWrite)
    };
    struct VelocitySlice { uint32_t _Offset; bool _Compact; };
    std::vector<VelocitySlice> offsets;
    if ( velocity.IsValid() )
    {
      accesses.push_back(Gpu::PassResourceAccess::WriteTexture(velocity, Gpu::ResourceState::ColorAttachment));
      if ( iScene.GetVertexBuffer().IsValid() )
        accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(iScene.GetVertexBuffer(), Gpu::ResourceState::ShaderRead));
      offsets.resize(instances.size());
      for ( uint32_t idx : gbufferInstances )
        offsets[idx] = { iScene.GetVelocityOffset(idx), iScene.HasCompactVelocity(idx) };
    }
    ioGraph.AddGraphicsPass(
      "Deferred_GBuffer", accesses,
      [pipe, addr, cameraAddr, indexBuffer, instances, gbufferInstances, iWidth, iHeight,
       velocity, offsets, dt = iCamera._MotionDeltaSeconds,
       rtAlbedoMetal, rtNormalRough, rtEmissionViewZ, rtMotion, rtDepth]( Gpu::CommandList & ioCmd ) {
        Gpu::RenderPassColorAttachment c0; c0._Texture = rtAlbedoMetal;   c0._LoadOp = Gpu::LoadOp::Clear;
        Gpu::RenderPassColorAttachment c1; c1._Texture = rtNormalRough;   c1._LoadOp = Gpu::LoadOp::Clear;
        Gpu::RenderPassColorAttachment c2; c2._Texture = rtEmissionViewZ; c2._LoadOp = Gpu::LoadOp::Clear;
        Gpu::RenderPassColorAttachment c3; c3._Texture = rtMotion;        c3._LoadOp = Gpu::LoadOp::Clear;
        Gpu::RenderPassDepthAttachment depthAtt;
        depthAtt._Texture    = rtDepth;
        depthAtt._LoadOp     = Gpu::LoadOp::Clear;
        depthAtt._ClearDepth = 1.0f;

        std::vector<Gpu::RenderPassColorAttachment> colors = { c0, c1, c2, c3 };
        if ( velocity.IsValid() )
        {
          Gpu::RenderPassColorAttachment motion;
          motion._Texture = velocity;
          motion._LoadOp = Gpu::LoadOp::Clear;
          colors.push_back(motion);
        }
        ioCmd.BeginRendering(iWidth, iHeight, colors, &depthAtt);
        ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
        ioCmd.SetScissor(0, 0, iWidth, iHeight);

        if ( indexBuffer.IsValid() && !gbufferInstances.empty() )
        {
          ioCmd.BindPipeline(pipe);
          ioCmd.BindBindlessSet(pipe, 0u);
          ioCmd.BindIndexBuffer(indexBuffer, false, 0u);

          for ( uint32_t idx : gbufferInstances )
          {
            const GpuInstanceData & inst = instances[idx];

            GBufferPushParams push;
            if ( velocity.IsValid() )
            {
              push._VelocityOffset = offsets[idx]._Offset;
              push._Compact = offsets[idx]._Compact ? 1u : 0u;
              push._PackedAddr = addr._VerticesAddr + uint64_t(push._VelocityOffset) * sizeof(GpuVertex);
            }
            push._DeltaSeconds = dt;
            push._VerticesAddr      = addr._VerticesAddr;
            push._InstancesAddr     = addr._InstancesAddr;
            push._MaterialsAddr     = addr._MaterialsAddr;
            push._CameraAddr        = cameraAddr;
            push._InstanceIndex     = idx;
            push._DefaultSamplerIdx = addr._DefaultSamplerIdx;

            ioCmd.PushConstants(pipe, &push, sizeof(push));
            ioCmd.DrawIndexed(inst._IndexCount, 1u, inst._IndexOffset, 0, 0u);
          }
        }

        ioCmd.EndRendering();
      });
  }

  // Pass 1b: Optional Deferred OBB Projected Decals (blends into rtAlbedoMetal.rgb prior to lighting)
  if ( iDecals && iDecals->IsInitialized() && ( iDecals->ActiveDecalCount() > 0u ) )
  {
    iDecals->RecordPass(
      ioGraph,
      iScene,
      iCamera,
      iWidth,
      iHeight,
      rtAlbedoMetal,
      rtNormalRough,
      rtMotion,
      rtDepth,
      pointSamplerIdx);
  }

  // Resolve RT backend & ensure Compute BVH is built on demand if ComputeBvh is selected
  const RayTraceBackend reqBackend = iHybrid ? iHybrid->_RtBackend : RayTraceBackend::Auto;
  const bool useHwRt = iAccel
    && ( reqBackend != RayTraceBackend::ComputeBvh )
    && HasHardwareRayPipelines()
    && iAccel->HasHwTlas();

  uint64_t bvhBufAddr = 0u;
  if ( iAccel )
  {
    if ( !useHwRt )
      iAccel->EnsureComputeBvh(iScene);

    const GpuComputeBvhAddresses bvhAddr = iAccel->GetComputeBvhAddresses();
    _Device->UploadBuffer(bvhAddrBuf, &bvhAddr, sizeof(bvhAddr));
    bvhBufAddr = _Device->GetBufferDeviceAddress(bvhAddrBuf);
  }

  // Optional Hybrid RT Passes (Shadows + GI/Reflections + NrdDenoiser or DLSS-RR)
  const bool wantShadows = iAccel && iHybrid && iHybrid->_EnableRtShadows;
  const bool wantGiRefl  = iAccel && iHybrid && iHybrid->_EnableRtGiReflections;
  const bool useDlssRr   = iUseDlssRr
    && ( iDlss != nullptr )
    && ( iDlssMode != DlssMode::Off )
    && iDlss->IsDlssRrSupported()
    && _PackDlssGuidesPipeline.IsValid()
    && ( wantShadows || wantGiRefl );
  // Bypass hand-crafted NrdDenoiser when DLSS-RR is active so the neural denoiser receives crisp raw RT signals
  const bool wantDenoise = ( wantShadows || wantGiRefl ) && iHybrid->_EnableDenoiser && !useDlssRr;
  uint32_t hybridFlags   = rasterSun ? 8u : 0u;

  Gpu::BufferHandle finalShadowBuf = _ShadowRawBuffer;
  Gpu::BufferHandle finalGiBuf     = _DiffuseGiRawBuffer;
  Gpu::BufferHandle finalReflBuf   = _SpecularReflRawBuffer;

  if ( ( wantShadows || wantGiRefl ) && EnsureHybridBuffers(iWidth, iHeight) )
  {
    const bool useHw = useHwRt;

    const uint32_t gx = ( iWidth  + 7u ) / 8u;
    const uint32_t gy = ( iHeight + 7u ) / 8u;

    if ( wantShadows )
    {
      HybridShadowParamsGpu sp;
      sp._InvViewProj       = iCamera._InvViewProj;
      sp._Width             = iWidth;
      sp._Height            = iHeight;
      sp._DepthTexIdx       = _Device->GetBindlessTextureIndex(rtDepth);
      sp._NormalRoughTexIdx = _Device->GetBindlessTextureIndex(rtNormalRough);
      sp._SamplerIdx        = pointSamplerIdx;
      sp._LightCount        = addr._LightCount;
      sp._FrameIndex        = iHybrid->_FrameIndex;
      sp._HalfRes           = iHybrid->_HalfResRtShadows ? 1u : 0u;
      sp._CameraPos[0]      = iCamera._CameraPos.x;
      sp._CameraPos[1]      = iCamera._CameraPos.y;
      sp._CameraPos[2]      = iCamera._CameraPos.z;
      sp._VerticesAddr      = addr._VerticesAddr;
      sp._IndicesAddr       = addr._IndicesAddr;
      sp._LightsAddr        = addr._LightsAddr;
      sp._BvhAddr           = bvhBufAddr;
      sp._ShadowOutAddr     = _Device->GetBufferDeviceAddress(_ShadowRawBuffer);
      _Device->UploadBuffer(shadowParamsBuf, &sp, sizeof(sp));

      ParamsAddrPush push { _Device->GetBufferDeviceAddress(shadowParamsBuf) };
      const Gpu::PipelineHandle pipe = useHw ? _RtShadowHwPipe : _RtShadowComputePipe;

      const uint32_t shadowGx = sp._HalfRes ? ( gx + 1u ) / 2u : gx;
      const uint32_t shadowGy = sp._HalfRes ? ( gy + 1u ) / 2u : gy;
      ioGraph.AddComputePass(
        "HybridRT_Shadows",
        {
          Gpu::PassResourceAccess::ReadTexture(rtDepth,       Gpu::ResourceState::ShaderRead),
          Gpu::PassResourceAccess::ReadTexture(rtNormalRough, Gpu::ResourceState::ShaderRead),
          Gpu::PassResourceAccess::WriteBuffer(_ShadowRawBuffer, Gpu::ResourceState::StorageReadWrite)
        },
        [pipe, push, shadowGx, shadowGy]( Gpu::CommandList & ioCmd ) {
          ioCmd.BindPipeline(pipe);
          ioCmd.BindBindlessSet(pipe, 0u);
          ioCmd.PushConstants(pipe, &push, sizeof(push));
          ioCmd.Dispatch(shadowGx, shadowGy, 1u);
        });

      hybridFlags |= 1u;
    }

    if ( wantGiRefl )
    {
      HybridGiReflParamsGpu gp;
      gp._InvViewProj        = iCamera._InvViewProj;
      gp._CameraPos[0]       = iCamera._CameraPos.x;
      gp._CameraPos[1]       = iCamera._CameraPos.y;
      gp._CameraPos[2]       = iCamera._CameraPos.z;
      gp._Width              = iWidth;
      gp._BackgroundColor[0] = iCamera._BackgroundColor.x;
      gp._BackgroundColor[1] = iCamera._BackgroundColor.y;
      gp._BackgroundColor[2] = iCamera._BackgroundColor.z;
      gp._Height             = iHeight;
      gp._DepthTexIdx        = _Device->GetBindlessTextureIndex(rtDepth);
      gp._NormalRoughTexIdx  = _Device->GetBindlessTextureIndex(rtNormalRough);
      gp._SamplerIdx         = pointSamplerIdx;
      gp._LightCount         = addr._LightCount;
      gp._FrameIndex         = iHybrid->_FrameIndex;
      gp._EnvMapTexIdx       = useSkyAtmo ? skyInfo._SkyLightEnvTexIdx : ( iCamera._EnableSkybox ? addr._EnvMapTexIdx : 0xFFFFFFFFu );
      gp._EnvMapSamplerIdx   = useSkyAtmo ? skyInfo._EnvSamplerIdx : addr._DefaultSamplerIdx;
      gp._SkyRotationRad     = useSkyAtmo ? 0.0f : iCamera._SkyRotationRadians;
      gp._VerticesAddr       = addr._VerticesAddr;
      gp._IndicesAddr        = addr._IndicesAddr;
      gp._InstancesAddr      = addr._InstancesAddr;
      gp._MaterialsAddr      = addr._MaterialsAddr;
      gp._LightsAddr         = addr._LightsAddr;
      gp._BvhAddr            = bvhBufAddr;
      gp._DiffuseGiOutAddr    = _Device->GetBufferDeviceAddress(_DiffuseGiRawBuffer);
      gp._SpecularReflOutAddr = _Device->GetBufferDeviceAddress(_SpecularReflRawBuffer);
      gp._DisableReflections  = iHybrid->_DisableReflections ? 1u : 0u;
      gp._GiSamplesPerPixel   = std::clamp(iHybrid->_GiSamplesPerPixel, 1u, 8u);
      _Device->UploadBuffer(giReflParamsBuf, &gp, sizeof(gp));

      ParamsAddrPush push { _Device->GetBufferDeviceAddress(giReflParamsBuf) };
      const Gpu::PipelineHandle pipe = useHw ? _RtGiReflHwPipe : _RtGiReflComputePipe;

      std::vector<Gpu::PassResourceAccess> giAccesses = {
        Gpu::PassResourceAccess::ReadTexture(rtDepth,       Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::ReadTexture(rtNormalRough, Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::WriteBuffer(_DiffuseGiRawBuffer,    Gpu::ResourceState::StorageReadWrite),
        Gpu::PassResourceAccess::WriteBuffer(_SpecularReflRawBuffer, Gpu::ResourceState::StorageReadWrite)
      };
      if ( useSkyAtmo )
        giAccesses.push_back(Gpu::PassResourceAccess::ReadTexture(skyInfo._SkyLightEnvTex, Gpu::ResourceState::ShaderRead));

      ioGraph.AddComputePass(
        "HybridRT_GiReflections",
        std::move(giAccesses),
        [pipe, push, gx, gy]( Gpu::CommandList & ioCmd ) {
          ioCmd.BindPipeline(pipe);
          ioCmd.BindBindlessSet(pipe, 0u);
          ioCmd.PushConstants(pipe, &push, sizeof(push));
          ioCmd.Dispatch(gx, gy, 1u);
        });

      hybridFlags |= 2u;
      if ( iHybrid->_DisableReflections )
        hybridFlags |= 4u;
    }

    if ( wantDenoise )
    {
      NrdDenoiserInputs dn;
      dn._Width                = iWidth;
      dn._Height               = iHeight;
      dn._NormalRoughTexture   = rtNormalRough;
      dn._EmissionViewZTexture = rtEmissionViewZ;
      dn._MotionTexture        = rtMotion;
      dn._PointSampler         = _PointSampler;
      dn._ShadowIn             = _ShadowRawBuffer;
      dn._ShadowOut            = _ShadowDenoisedBuffer;
      dn._DiffuseGiIn          = _DiffuseGiRawBuffer;
      dn._DiffuseGiOut         = _DiffuseGiDenoisedBuffer;
      dn._SpecularReflIn       = _SpecularReflRawBuffer;
      dn._SpecularReflOut      = _SpecularReflDenoisedBuffer;
      dn._DenoiseShadow        = wantShadows;
      dn._DenoiseGiRefl        = wantGiRefl;
      dn._ResetHistory         = iHybrid->_ResetGiHistory || ( iHybrid->_FrameIndex == 0u );

      _Denoiser.RecordDenoise(ioGraph, dn);

      finalShadowBuf = _ShadowDenoisedBuffer;
      finalGiBuf     = _DiffuseGiDenoisedBuffer;
      finalReflBuf   = _SpecularReflDenoisedBuffer;
    }
    else
    {
      finalShadowBuf = _ShadowRawBuffer;
      finalGiBuf     = _DiffuseGiRawBuffer;
      finalReflBuf   = _SpecularReflRawBuffer;
    }
  }

  // Pass 2: Deferred PBR Lighting (+ Optional Hybrid RT composite)
  {
    const Gpu::PipelineHandle pipe = _LightingPipeline;
    LightingPushParams push;
    push._LightsAddr          = addr._LightsAddr;
    push._CameraAddr          = cameraAddr;
    push._ShadowMaskAddr      = ( ( hybridFlags & 1u ) != 0u ) ? _Device->GetBufferDeviceAddress(finalShadowBuf) : 0u;
    push._DiffuseGiAddr       = ( ( hybridFlags & 2u ) != 0u ) ? _Device->GetBufferDeviceAddress(finalGiBuf)     : 0u;
    push._SpecularReflAddr    = ( ( hybridFlags & 2u ) != 0u ) ? _Device->GetBufferDeviceAddress(finalReflBuf)   : 0u;
    push._LightCount          = addr._LightCount;
    push._AlbedoMetalTexIdx   = _Device->GetBindlessTextureIndex(rtAlbedoMetal);
    push._NormalRoughTexIdx   = _Device->GetBindlessTextureIndex(rtNormalRough);
    push._EmissionViewZTexIdx = _Device->GetBindlessTextureIndex(rtEmissionViewZ);
    push._DepthTexIdx         = _Device->GetBindlessTextureIndex(rtDepth);
    push._SamplerIdx          = pointSamplerIdx;
    push._HybridFlags         = hybridFlags;
    push._MotionDielF0TexIdx  = _Device->GetBindlessTextureIndex(rtMotion);

    std::vector<Gpu::PassResourceAccess> accesses = {
      Gpu::PassResourceAccess::ReadTexture(rtAlbedoMetal,   Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadTexture(rtNormalRough,   Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadTexture(rtEmissionViewZ, Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadTexture(rtMotion,        Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadTexture(rtDepth,         Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::WriteTexture(rtHdr,          Gpu::ResourceState::ColorAttachment)
    };
    if ( rasterSun )
    {
      accesses.push_back(Gpu::PassResourceAccess::ReadTexture(_StaticSunMap, Gpu::ResourceState::ShaderRead));
      accesses.push_back(Gpu::PassResourceAccess::ReadTexture(dynamicSunMap, Gpu::ResourceState::ShaderRead));
    }
    if ( ( hybridFlags & 1u ) != 0u )
      accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(finalShadowBuf, Gpu::ResourceState::ShaderRead));
    if ( ( hybridFlags & 2u ) != 0u )
    {
      accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(finalGiBuf,   Gpu::ResourceState::ShaderRead));
      accesses.push_back(Gpu::PassResourceAccess::ReadBuffer(finalReflBuf, Gpu::ResourceState::ShaderRead));
    }
    if ( useSkyAtmo )
    {
      accesses.push_back(Gpu::PassResourceAccess::ReadTexture(skyInfo._TransmittanceLutTex, Gpu::ResourceState::ShaderRead));
      accesses.push_back(Gpu::PassResourceAccess::ReadTexture(skyInfo._SkyViewLutTex,       Gpu::ResourceState::ShaderRead));
      accesses.push_back(Gpu::PassResourceAccess::ReadTexture(skyInfo._AerialPerspLutTex,   Gpu::ResourceState::ShaderRead));
      accesses.push_back(Gpu::PassResourceAccess::ReadTexture(skyInfo._SkyLightEnvTex,      Gpu::ResourceState::ShaderRead));
    }

    ioGraph.AddGraphicsPass(
      "Deferred_Lighting",
      std::move(accesses),
      [pipe, push, iWidth, iHeight, rtHdr]( Gpu::CommandList & ioCmd ) {
        Gpu::RenderPassColorAttachment c0;
        c0._Texture = rtHdr;
        c0._LoadOp  = Gpu::LoadOp::DontCare;

        ioCmd.BeginRendering(iWidth, iHeight, { c0 });
        ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
        ioCmd.SetScissor(0, 0, iWidth, iHeight);
        ioCmd.BindPipeline(pipe);
        ioCmd.BindBindlessSet(pipe, 0u);
        ioCmd.PushConstants(pipe, &push, sizeof(push));
        ioCmd.Draw(3u);
        ioCmd.EndRendering();
      });
  }

  // Pass 2a: Tessendorf FFT Ocean Water Pass (Displaced Grid + Beer-Lambert Refraction + Foam)
  if ( useOceanPass )
  {
    const OceanSurfaceGpuInfo oceanInfo = iOcean->GetGpuInfo();
    if ( oceanInfo._Valid && oceanInfo._GridIndexBuffer.IsValid() && ( oceanInfo._GridIndexCount > 0u ) )
    {
      const Gpu::TextureHandle rtOpaqueColor = ioGraph.CreateTransientTexture(
        *_Device, "DeferredOpaqueCopy",
        makeTargetDesc(Gpu::Format::RGBA16Float, Gpu::TextureUsage::ColorAttachment, "DeferredOpaqueCopy"));

      const RTRT::WaterSettings & ws = activeWater->_Settings;

      OceanWaterParamsGpu op;
      op._GridUvsAddr        = oceanInfo._GridUvBufAddr;
      op._LightsAddr         = addr._LightsAddr;
      op._CameraAddr         = cameraAddr;
      op._LightCount         = addr._LightCount;
      op._DispTexIdx0        = oceanInfo._DispTexIdx[0];
      op._DispTexIdx1        = oceanInfo._DispTexIdx[1];
      op._NormFoamTexIdx0    = oceanInfo._NormalFoamTexIdx[0];
      op._NormFoamTexIdx1    = oceanInfo._NormalFoamTexIdx[1];
      op._RepeatSamplerIdx   = oceanInfo._RepeatSamplerIdx;
      op._SceneColorTexIdx   = _Device->GetBindlessTextureIndex(rtHdr);
      op._DepthTexIdx        = _Device->GetBindlessTextureIndex(rtDepth);
      op._PointSamplerIdx    = pointSamplerIdx;
      op._EnableRefraction   = 1u;
      op._WaterCenter[0]     = activeWater->_Center.x;
      op._WaterCenter[1]     = activeWater->_Center.y;
      op._WaterCenter[2]     = activeWater->_Center.z;
      op._WaterLevel         = activeWater->_WaterLevel;
      op._WaterSize[0]       = activeWater->_Size.x;
      op._WaterSize[1]       = activeWater->_Size.y;
      op._PatchSize0         = oceanInfo._PatchSize[0];
      op._PatchSize1         = oceanInfo._PatchSize[1];
      op._ShallowColor[0]    = ws._ShallowColor.x;
      op._ShallowColor[1]    = ws._ShallowColor.y;
      op._ShallowColor[2]    = ws._ShallowColor.z;
      op._Choppiness         = ws._Choppiness;
      op._DeepColor[0]       = ws._DeepColor.x;
      op._DeepColor[1]       = ws._DeepColor.y;
      op._DeepColor[2]       = ws._DeepColor.z;
      op._Time               = activeWater->_SimulationTime;
      op._Absorption[0]      = ws._Absorption.x;
      op._Absorption[1]      = ws._Absorption.y;
      op._Absorption[2]      = ws._Absorption.z;
      op._Roughness          = ws._Roughness;
      op._ScatterColor[0]    = ws._ScatterColor.x;
      op._ScatterColor[1]    = ws._ScatterColor.y;
      op._ScatterColor[2]    = ws._ScatterColor.z;
      op._ScatterIntensity   = ws._ScatterIntensity;
      op._IOR                = ws._IOR;
      op._FoamThreshold      = ws._FoamThreshold;
      op._FoamShoreDepth     = ws._FoamShoreDepth;
      op._DepthFade          = ws._DepthFade;
      op._RefractionStrength = ws._RefractionStrength;

      op._SceneColorTexIdx = _Device->GetBindlessTextureIndex(rtOpaqueColor);
      _Device->UploadBuffer(oceanParamsBuf, &op, sizeof(op));

      const uint64_t opAddr = _Device->GetBufferDeviceAddress(oceanParamsBuf);
      const uint32_t hdrTexIdx = _Device->GetBindlessTextureIndex(rtHdr);
      const Gpu::PipelineHandle copyPipe   = _OceanCopyPipeline;
      const Gpu::PipelineHandle oceanPipe  = _OceanWaterPipeline;
      const Gpu::BufferHandle   gridIdxBuf = oceanInfo._GridIndexBuffer;
      const uint32_t            gridIdxCnt = oceanInfo._GridIndexCount;

      OceanWaterPushParams oceanPush { opAddr, hdrTexIdx, pointSamplerIdx };

      ioGraph.AddGraphicsPass(
        "Deferred_OceanCopy",
        {
          Gpu::PassResourceAccess::ReadTexture(rtHdr,          Gpu::ResourceState::ShaderRead),
          Gpu::PassResourceAccess::WriteTexture(rtOpaqueColor, Gpu::ResourceState::ColorAttachment)
        },
        [copyPipe, oceanPush, iWidth, iHeight, rtOpaqueColor]( Gpu::CommandList & ioCmd ) {
          Gpu::RenderPassColorAttachment c0;
          c0._Texture = rtOpaqueColor;
          c0._LoadOp  = Gpu::LoadOp::DontCare;
          ioCmd.BeginRendering(iWidth, iHeight, { c0 });
          ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
          ioCmd.SetScissor(0, 0, iWidth, iHeight);
          ioCmd.BindPipeline(copyPipe);
          ioCmd.BindBindlessSet(copyPipe, 0u);
          ioCmd.PushConstants(copyPipe, &oceanPush, sizeof(oceanPush));
          ioCmd.Draw(3u);
          ioCmd.EndRendering();
        });

      ioGraph.AddGraphicsPass(
        "Deferred_OceanWater",
        {
          Gpu::PassResourceAccess::ReadTexture(rtOpaqueColor,             Gpu::ResourceState::ShaderRead),
          Gpu::PassResourceAccess::ReadTexture(rtDepth,                   Gpu::ResourceState::ShaderRead),
          Gpu::PassResourceAccess::ReadTexture(oceanInfo._DispTex[0],     Gpu::ResourceState::ShaderRead),
          Gpu::PassResourceAccess::ReadTexture(oceanInfo._DispTex[1],     Gpu::ResourceState::ShaderRead),
          Gpu::PassResourceAccess::ReadTexture(oceanInfo._NormalFoamTex[0], Gpu::ResourceState::ShaderRead),
          Gpu::PassResourceAccess::ReadTexture(oceanInfo._NormalFoamTex[1], Gpu::ResourceState::ShaderRead),
          Gpu::PassResourceAccess::WriteTexture(rtHdr,                    Gpu::ResourceState::ColorAttachment)
        },
        [oceanPipe, oceanPush, gridIdxBuf, gridIdxCnt, iWidth, iHeight, rtHdr]( Gpu::CommandList & ioCmd ) {
          Gpu::RenderPassColorAttachment c0;
          c0._Texture = rtHdr;
          c0._LoadOp  = Gpu::LoadOp::Load;
          c0._StoreOp = Gpu::StoreOp::Store;

          ioCmd.BeginRendering(iWidth, iHeight, { c0 });
          ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
          ioCmd.SetScissor(0, 0, iWidth, iHeight);
          ioCmd.BindPipeline(oceanPipe);
          ioCmd.BindBindlessSet(oceanPipe, 0u);
          ioCmd.BindIndexBuffer(gridIdxBuf, false, 0u);
          ioCmd.PushConstants(oceanPipe, &oceanPush, sizeof(oceanPush));
          ioCmd.DrawIndexed(gridIdxCnt, 1u, 0u, 0, 0u);
          ioCmd.EndRendering();
        });
    }
  }

  // Pass 2b: Forward Transparency & Dielectric Glass Reflection Pass (back-to-front over rtHdr)
  if ( !transparentOrder.empty() && transparentParamsBuf.IsValid() )
  {
    TransparentParamsGpu tp;
    tp._VerticesAddr      = addr._VerticesAddr;
    tp._IndicesAddr       = addr._IndicesAddr;
    tp._InstancesAddr     = addr._InstancesAddr;
    tp._MaterialsAddr     = addr._MaterialsAddr;
    tp._LightsAddr        = addr._LightsAddr;
    tp._CameraAddr        = cameraAddr;
    tp._BvhAddr           = bvhBufAddr;
    tp._LightCount        = addr._LightCount;
    tp._DefaultSamplerIdx = addr._DefaultSamplerIdx;
    _Device->UploadBuffer(transparentParamsBuf, &tp, sizeof(tp));

    const uint64_t tpAddr = _Device->GetBufferDeviceAddress(transparentParamsBuf);
    const Gpu::PipelineHandle pipe = ( useHwRt && _TransparentHwPipe.IsValid() )
      ? _TransparentHwPipe
      : _TransparentComputePipe;
    const uint32_t hasAccel = ( iAccel != nullptr ) ? 1u : 0u;
    const std::vector<GpuInstanceData> instances = cpuInstances;
    const Gpu::BufferHandle indexBuffer          = iScene.GetIndexBuffer();

    ioGraph.AddGraphicsPass(
      "Deferred_Transparent",
      {
        Gpu::PassResourceAccess::WriteTexture(rtHdr,   Gpu::ResourceState::ColorAttachment),
        Gpu::PassResourceAccess::WriteTexture(rtDepth, Gpu::ResourceState::DepthStencilWrite)
      },
      [pipe, tpAddr, hasAccel, indexBuffer, instances, transparentOrder, iWidth, iHeight, rtHdr, rtDepth]( Gpu::CommandList & ioCmd ) {
        Gpu::RenderPassColorAttachment c0;
        c0._Texture = rtHdr;
        c0._LoadOp  = Gpu::LoadOp::Load;
        c0._StoreOp = Gpu::StoreOp::Store;

        Gpu::RenderPassDepthAttachment depthAtt;
        depthAtt._Texture = rtDepth;
        depthAtt._LoadOp  = Gpu::LoadOp::Load;
        depthAtt._StoreOp = Gpu::StoreOp::Store;

        ioCmd.BeginRendering(iWidth, iHeight, { c0 }, &depthAtt);
        ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
        ioCmd.SetScissor(0, 0, iWidth, iHeight);

        if ( indexBuffer.IsValid() && pipe.IsValid() )
        {
          ioCmd.BindPipeline(pipe);
          ioCmd.BindBindlessSet(pipe, 0u);
          ioCmd.BindIndexBuffer(indexBuffer, false, 0u);

          for ( uint32_t idx : transparentOrder )
          {
            const GpuInstanceData & inst = instances[idx];
            TransparentPushParams push;
            push._ParamsAddr    = tpAddr;
            push._InstanceIndex = idx;
            push._HasAccel      = hasAccel;

            ioCmd.PushConstants(pipe, &push, sizeof(push));
            ioCmd.DrawIndexed(inst._IndexCount, 1u, inst._IndexOffset, 0, 0u);
          }
        }

        ioCmd.EndRendering();
      });
  }

  // Pass 2c: Optional 3D Mesh Particles & Soft-Depth HDR Billboard Particles (into linear rtHdr)
  if ( iParticles && iParticles->IsInitialized() && ( iParticles->ActiveParticleCount() > 0u ) )
  {
    iParticles->RecordPasses(
      ioGraph,
      iScene,
      iCamera,
      iWidth,
      iHeight,
      rtHdr,
      rtDepth,
      pointSamplerIdx);
  }

  // Pass 2c-2: Optional Screen-Space Sun/Moon Shafts (Half-Res Mask + Additive Radial Blur into rtHdr)
  if ( useSkyAtmo && skyInfo._SunShaftsEnabled && _SunShaftsMaskPipeline.IsValid() && _SunShaftsCompositePipeline.IsValid() )
  {
    const Vec3 camFwd = ( glm::length(iCamera._CameraForward) > 1e-5f )
      ? glm::normalize(iCamera._CameraForward)
      : Vec3(0.0f, 0.0f, -1.0f);
    const Vec3 lightDir = ( glm::length(skyInfo._DominantLightDir) > 1e-5f )
      ? glm::normalize(skyInfo._DominantLightDir)
      : Vec3(0.0f, 1.0f, 0.0f);
    const float cosFacing = glm::dot(camFwd, lightDir);
    if ( cosFacing > 0.05f )
    {
      const Mat4x4 unjitVP = ( iCamera._UnjitteredViewProj != Mat4x4(1.0f) ) ? iCamera._UnjitteredViewProj : iCamera._ViewProj;
      const Vec4   clip    = unjitVP * Vec4(iCamera._CameraPos + lightDir * 1000.0f, 1.0f);
      if ( clip.w > 1e-4f )
      {
        const Vec2  lightScreenUv = ( Vec2(clip.x, clip.y) / clip.w ) * 0.5f + Vec2(0.5f);
        const float t             = std::clamp(( cosFacing - 0.05f ) / 0.40f, 0.0f, 1.0f);
        const float facingFade    = t * t * ( 3.0f - 2.0f * t );
        const float effIntensity  = skyInfo._SunShaftIntensity * facingFade;

        if ( effIntensity > 1e-4f )
        {
          const uint32_t halfW = std::max(1u, iWidth / 2u);
          const uint32_t halfH = std::max(1u, iHeight / 2u);

          Gpu::TextureDesc maskDesc;
          maskDesc._Width     = halfW;
          maskDesc._Height    = halfH;
          maskDesc._Format    = Gpu::Format::RGBA16Float;
          maskDesc._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::Sampled;
          maskDesc._DebugName = "DeferredSunShaftsMask";
          const Gpu::TextureHandle rtShaftMask = ioGraph.CreateTransientTexture(*_Device, "DeferredSunShaftsMask", maskDesc);

          SunShaftsPushParams maskPush;
          maskPush._SourceTexIdx     = _Device->GetBindlessTextureIndex(rtHdr);
          maskPush._DepthTexIdx      = _Device->GetBindlessTextureIndex(rtDepth);
          maskPush._LinearSamplerIdx = skyInfo._ClampSamplerIdx;
          maskPush._PointSamplerIdx  = pointSamplerIdx;
          maskPush._LightScreenUv[0] = lightScreenUv.x;
          maskPush._LightScreenUv[1] = lightScreenUv.y;
          maskPush._Aspect           = static_cast<float>(iWidth) / static_cast<float>(std::max(1u, iHeight));
          maskPush._Intensity        = effIntensity;
          maskPush._TexelSize[0]     = 1.0f / static_cast<float>(iWidth);
          maskPush._TexelSize[1]     = 1.0f / static_cast<float>(iHeight);
          maskPush._Decay            = skyInfo._SunShaftDecay;
          maskPush._Density          = skyInfo._SunShaftDensity;
          maskPush._LightColor[0]    = skyInfo._DominantLightColor.x;
          maskPush._LightColor[1]    = skyInfo._DominantLightColor.y;
          maskPush._LightColor[2]    = skyInfo._DominantLightColor.z;

          const Gpu::PipelineHandle maskPipe = _SunShaftsMaskPipeline;
          ioGraph.AddGraphicsPass(
            "Deferred_SunShaftsMask",
            {
              Gpu::PassResourceAccess::ReadTexture(rtHdr,       Gpu::ResourceState::ShaderRead),
              Gpu::PassResourceAccess::ReadTexture(rtDepth,     Gpu::ResourceState::ShaderRead),
              Gpu::PassResourceAccess::WriteTexture(rtShaftMask, Gpu::ResourceState::ColorAttachment)
            },
            [maskPipe, maskPush, halfW, halfH, rtShaftMask]( Gpu::CommandList & ioCmd ) {
              Gpu::RenderPassColorAttachment c0;
              c0._Texture = rtShaftMask;
              c0._LoadOp  = Gpu::LoadOp::DontCare;
              ioCmd.BeginRendering(halfW, halfH, { c0 });
              ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(halfW), static_cast<float>(halfH));
              ioCmd.SetScissor(0, 0, halfW, halfH);
              ioCmd.BindPipeline(maskPipe);
              ioCmd.BindBindlessSet(maskPipe, 0u);
              ioCmd.PushConstants(maskPipe, &maskPush, sizeof(maskPush));
              ioCmd.Draw(3u);
              ioCmd.EndRendering();
            });

          SunShaftsPushParams compPush = maskPush;
          compPush._SourceTexIdx = _Device->GetBindlessTextureIndex(rtShaftMask);
          compPush._TexelSize[0] = 1.0f / static_cast<float>(halfW);
          compPush._TexelSize[1] = 1.0f / static_cast<float>(halfH);

          const Gpu::PipelineHandle compPipe = _SunShaftsCompositePipeline;
          ioGraph.AddGraphicsPass(
            "Deferred_SunShaftsComposite",
            {
              Gpu::PassResourceAccess::ReadTexture(rtShaftMask, Gpu::ResourceState::ShaderRead),
              Gpu::PassResourceAccess::WriteTexture(rtHdr,      Gpu::ResourceState::ColorAttachment)
            },
            [compPipe, compPush, iWidth, iHeight, rtHdr]( Gpu::CommandList & ioCmd ) {
              Gpu::RenderPassColorAttachment c0;
              c0._Texture = rtHdr;
              c0._LoadOp  = Gpu::LoadOp::Load;
              c0._StoreOp = Gpu::StoreOp::Store;
              ioCmd.BeginRendering(iWidth, iHeight, { c0 });
              ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
              ioCmd.SetScissor(0, 0, iWidth, iHeight);
              ioCmd.BindPipeline(compPipe);
              ioCmd.BindBindlessSet(compPipe, 0u);
              ioCmd.PushConstants(compPipe, &compPush, sizeof(compPush));
              ioCmd.Draw(3u);
              ioCmd.EndRendering();
            });
        }
      }
    }
  }

  // Pass 2d: Optional NVIDIA DLSS Super Resolution / Ray Reconstruction (renderRes -> displayRes linear HDR)
  const uint32_t outW = ( iOutputWidth  > 0u ) ? iOutputWidth  : iWidth;
  const uint32_t outH = ( iOutputHeight > 0u ) ? iOutputHeight : iHeight;
  Gpu::TextureHandle postHdrInput = rtHdr;
  bool dlssEvaluated = false;

  if ( iDlss && ( iDlssMode != DlssMode::Off ) && ( useDlssRr || iDlss->IsDlssSrSupported() ) )
  {
    Gpu::TextureHandle rtDlssDiffAlb;
    Gpu::TextureHandle rtDlssSpecAlb;
    Gpu::TextureHandle rtDlssSpecHitDist;
    Gpu::TextureHandle rtDlssMotion;

    if ( useDlssRr )
    {
      rtDlssDiffAlb     = ioGraph.CreateTransientTexture(*_Device, "DeferredDlssDiffAlbedo",  makeTargetDesc(Gpu::Format::RGBA16Float, Gpu::TextureUsage::ColorAttachment, "DeferredDlssDiffAlbedo"));
      rtDlssSpecAlb     = ioGraph.CreateTransientTexture(*_Device, "DeferredDlssSpecAlbedo",  makeTargetDesc(Gpu::Format::RGBA16Float, Gpu::TextureUsage::ColorAttachment, "DeferredDlssSpecAlbedo"));
      rtDlssSpecHitDist = ioGraph.CreateTransientTexture(*_Device, "DeferredDlssSpecHitDist", makeTargetDesc(Gpu::Format::R16Float,    Gpu::TextureUsage::ColorAttachment, "DeferredDlssSpecHitDist"));
      rtDlssMotion      = ioGraph.CreateTransientTexture(*_Device, "DeferredDlssMotion",      makeTargetDesc(Gpu::Format::RG16Float,   Gpu::TextureUsage::ColorAttachment, "DeferredDlssMotion"));

      const bool hasSpecBuf = ( ( hybridFlags & 2u ) != 0u ) && finalReflBuf.IsValid();
      PackDeferredDlssPushParams packPush;
      packPush._CameraAddr         = cameraAddr;
      packPush._SpecularReflAddr   = hasSpecBuf ? _Device->GetBufferDeviceAddress(finalReflBuf) : 0u;
      packPush._AlbedoMetalTexIdx  = _Device->GetBindlessTextureIndex(rtAlbedoMetal);
      packPush._NormalRoughTexIdx  = _Device->GetBindlessTextureIndex(rtNormalRough);
      packPush._MotionDielF0TexIdx = _Device->GetBindlessTextureIndex(rtMotion);
      packPush._DepthTexIdx        = _Device->GetBindlessTextureIndex(rtDepth);
      packPush._SamplerIdx         = pointSamplerIdx;
      packPush._HasSpecReflBuf     = hasSpecBuf ? 1u : 0u;

      std::vector<Gpu::PassResourceAccess> packAccesses = {
        Gpu::PassResourceAccess::ReadTexture(rtAlbedoMetal,      Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::ReadTexture(rtNormalRough,      Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::ReadTexture(rtMotion,           Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::ReadTexture(rtDepth,            Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::WriteTexture(rtDlssDiffAlb,     Gpu::ResourceState::ColorAttachment),
        Gpu::PassResourceAccess::WriteTexture(rtDlssSpecAlb,     Gpu::ResourceState::ColorAttachment),
        Gpu::PassResourceAccess::WriteTexture(rtDlssSpecHitDist, Gpu::ResourceState::ColorAttachment),
        Gpu::PassResourceAccess::WriteTexture(rtDlssMotion,      Gpu::ResourceState::ColorAttachment)
      };
      if ( hasSpecBuf )
        packAccesses.push_back(Gpu::PassResourceAccess::ReadBuffer(finalReflBuf, Gpu::ResourceState::ShaderRead));

      const Gpu::PipelineHandle packPipe = _PackDlssGuidesPipeline;
      ioGraph.AddGraphicsPass(
        "Deferred_PackDlssGuides",
        std::move(packAccesses),
        [packPipe, packPush, iWidth, iHeight, rtDlssDiffAlb, rtDlssSpecAlb, rtDlssSpecHitDist, rtDlssMotion]( Gpu::CommandList & ioCmd ) {
          Gpu::RenderPassColorAttachment atts[4];
          atts[0]._Texture = rtDlssDiffAlb;     atts[0]._LoadOp = Gpu::LoadOp::DontCare;
          atts[1]._Texture = rtDlssSpecAlb;     atts[1]._LoadOp = Gpu::LoadOp::DontCare;
          atts[2]._Texture = rtDlssSpecHitDist; atts[2]._LoadOp = Gpu::LoadOp::DontCare;
          atts[3]._Texture = rtDlssMotion;      atts[3]._LoadOp = Gpu::LoadOp::DontCare;

          ioCmd.BeginRendering(iWidth, iHeight, { atts[0], atts[1], atts[2], atts[3] });
          ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
          ioCmd.SetScissor(0, 0, iWidth, iHeight);
          ioCmd.BindPipeline(packPipe);
          ioCmd.BindBindlessSet(packPipe, 0u);
          ioCmd.PushConstants(packPipe, &packPush, sizeof(packPush));
          ioCmd.Draw(3u);
          ioCmd.EndRendering();
        });
    }

    Gpu::TextureDesc upDesc;
    upDesc._Width     = outW;
    upDesc._Height    = outH;
    upDesc._Format    = Gpu::Format::RGBA16Float;
    upDesc._Usage     = Gpu::TextureUsage::Storage | Gpu::TextureUsage::Sampled;
    upDesc._DebugName = "DeferredDLSS_Out";
    const Gpu::TextureHandle rtUpscaledHdr = ioGraph.CreateTransientTexture(*_Device, "DeferredDLSS_Out", upDesc);

    const Mat4x4 curUnjitVP  = ( iCamera._UnjitteredViewProj != Mat4x4(1.0f) ) ? iCamera._UnjitteredViewProj : iCamera._ViewProj;
    const Mat4x4 invCurVP    = glm::inverse(curUnjitVP);
    const Mat4x4 clipToPrev  = iCamera._PrevViewProj * invCurVP;
    const Mat4x4 prevToClip  = curUnjitVP * glm::inverse(iCamera._PrevViewProj);

    DlssEvaluateInputs dlssIn;
    dlssIn._RenderWidth          = iWidth;
    dlssIn._RenderHeight         = iHeight;
    dlssIn._DisplayWidth         = outW;
    dlssIn._DisplayHeight        = outH;
    dlssIn._Mode                 = iDlssMode;
    dlssIn._UseRayReconstruction = useDlssRr;
    dlssIn._Reset                = iDlssReset;
    dlssIn._FrameIndex           = iHybrid ? iHybrid->_FrameIndex : 0u;
    dlssIn._JitterOffsetPixels   = iCamera._JitterOffsetPixels;
    dlssIn._MvecScale            = useDlssRr ? Vec2(1.0f, 1.0f) : Vec2(-1.0f, -1.0f);
    dlssIn._DepthInverted        = false;
    dlssIn._Orthographic         = iCamera._Orthographic;
    dlssIn._CameraViewToClip     = iCamera._ProjMatrix;
    dlssIn._ClipToCameraView     = glm::inverse(iCamera._ProjMatrix);
    dlssIn._ClipToPrevClip       = clipToPrev;
    dlssIn._PrevClipToClip       = prevToClip;
    dlssIn._WorldToCameraView    = iCamera._ViewMatrix;
    dlssIn._CameraViewToWorld    = glm::inverse(iCamera._ViewMatrix);
    dlssIn._CameraPos            = iCamera._CameraPos;
    dlssIn._CameraRight          = iCamera._CameraRight;
    dlssIn._CameraUp             = iCamera._CameraUp;
    dlssIn._CameraForward        = iCamera._CameraForward;
    dlssIn._CameraNear           = iCamera._Near;
    dlssIn._CameraFar            = iCamera._Far;
    dlssIn._CameraFovYRad        = iCamera._FovYRadians;
    dlssIn._CameraAspect         = static_cast<float>(outW) / static_cast<float>(std::max(1u, outH));
    dlssIn._ColorIn              = rtHdr;
    dlssIn._ColorOut             = rtUpscaledHdr;
    dlssIn._Depth                = rtDepth;
    dlssIn._MotionVectors        = useDlssRr ? rtDlssMotion : rtMotion;
    if ( useDlssRr )
    {
      dlssIn._DiffuseAlbedo   = rtDlssDiffAlb;
      dlssIn._SpecularAlbedo  = rtDlssSpecAlb;
      dlssIn._NormalRoughness = rtNormalRough;
      dlssIn._SpecularHitDist = rtDlssSpecHitDist;
    }

    if ( iDlss->RecordEvaluate(ioGraph, dlssIn) )
    {
      postHdrInput  = rtUpscaledHdr;
      dlssEvaluated = true;
    }
  }

  // Pass 3: Post-Process (Exposure + ACES ToneMapping + Linear->sRGB + Optional Resolution Scaling)
  {
    const bool isScaled = !dlssEvaluated && ( ( outW != iWidth ) || ( outH != iHeight ) );

    const Gpu::PipelineHandle pipe = _PostProcessPipeline;
    PostProcessPushParams push;
    push._HdrTexIdx   = _Device->GetBindlessTextureIndex(postHdrInput);
    const bool fxaa = iCamera._FXAA && !dlssEvaluated;
    push._SamplerIdx  = ( isScaled || fxaa ) ? addr._DefaultSamplerIdx : pointSamplerIdx;
    if ( fxaa )
      push._FxaaTexelSize = Vec2(1.0f / iWidth, 1.0f / iHeight);
    push._Exposure    = iCamera._Exposure;
    push._ToneMapping = ( _OutputFormat == Gpu::Format::RGBA32Float ) ? 2u : ( iCamera._ToneMapping ? 1u : 0u );

    if ( fxaa && iCamera._FastFXAA && push._ToneMapping == 1u )
      push._ToneMapping = 3u;

    std::vector<Gpu::PassResourceAccess> accesses = {
      Gpu::PassResourceAccess::ReadTexture(postHdrInput,  Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::WriteTexture(iFinalOutput, Gpu::ResourceState::ColorAttachment)
    };
    if ( velocity.IsValid() )
    {
      accesses.push_back(Gpu::PassResourceAccess::ReadTexture(velocity, Gpu::ResourceState::ShaderRead));
      accesses.push_back(Gpu::PassResourceAccess::ReadTexture(rtEmissionViewZ, Gpu::ResourceState::ShaderRead));
      push._Velocity = _Device->GetBindlessTextureIndex(velocity);
      push._ViewZ = _Device->GetBindlessTextureIndex(rtEmissionViewZ);
      push._PointSampler = pointSamplerIdx;
      push._Pairs = iCamera._BlurPairs;
      // Medium filters linear HDR and applies the display transform once.
      if ( iCamera._BlurPairs == 2u && push._ToneMapping == 1u )
        push._ToneMapping = 3u;
      push._OutputSize = Vec2(outW, outH);
      push._Shutter = iCamera._ShutterFraction * std::min(1.0f, 1.0f / (60.0f * iCamera._MotionDeltaSeconds));
      push._MaxPixels = iCamera._MaxBlurPixels1080 * outH / 1080.0f;
    }
    ioGraph.AddGraphicsPass(
      "Deferred_PostProcess", accesses,
      [pipe, push, outW, outH, iFinalOutput]( Gpu::CommandList & ioCmd ) {
        Gpu::RenderPassColorAttachment c0;
        c0._Texture = iFinalOutput;
        c0._LoadOp  = Gpu::LoadOp::DontCare;

        ioCmd.BeginRendering(outW, outH, { c0 });
        ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(outW), static_cast<float>(outH));
        ioCmd.SetScissor(0, 0, outW, outH);
        ioCmd.BindPipeline(pipe);
        ioCmd.BindBindlessSet(pipe, 0u);
        ioCmd.PushConstants(pipe, &push, sizeof(push));
        ioCmd.Draw(3u);
        ioCmd.EndRendering();
      });
  }
}

// ----------------------------------------------------------------------------
// Headless CPU Image Readback Helper
// ----------------------------------------------------------------------------

bool DeferredPipeline::RenderToCpuImage(
  GpuScene &                     iScene,
  const DeferredCameraData &     iCamera,
  uint32_t                       iWidth,
  uint32_t                       iHeight,
  std::vector<uint8_t> &         oRgba8,
  const GpuAccelStruct *         iAccel,
  const DeferredHybridSettings * iHybrid,
  OceanSimulation *              iOcean,
  SkyAtmosphere *                iSky,
  DecalSystem *                  iDecals,
  ParticleSystem *               iParticles )
{
  if ( !_Initialized || !_Device || ( iWidth == 0u ) || ( iHeight == 0u ) )
    return false;

  Gpu::TextureDesc outDesc;
  outDesc._Width     = iWidth;
  outDesc._Height    = iHeight;
  outDesc._Format    = Gpu::Format::RGBA8Unorm;
  outDesc._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::TransferSrc;
  outDesc._DebugName = "DeferredHeadlessOut";
  Gpu::TextureHandle outTex = _Device->CreateTexture(outDesc);
  if ( !outTex.IsValid() )
    return false;

  const size_t byteSize = static_cast<size_t>(iWidth) * static_cast<size_t>(iHeight) * 4u;
  Gpu::BufferDesc readbackDesc;
  readbackDesc._Size        = byteSize;
  readbackDesc._Usage       = Gpu::BufferUsage::TransferDst;
  readbackDesc._MemoryUsage = Gpu::MemoryUsage::GpuToCpu;
  Gpu::BufferHandle readbackBuf = _Device->CreateBuffer(readbackDesc);
  if ( !readbackBuf.IsValid() )
  {
    _Device->DestroyTexture(outTex);
    return false;
  }

  Gpu::RenderGraph graph;
  graph.ImportTexture("FinalOut", outTex, Gpu::ResourceState::Undefined);
  RecordFrame(graph, iScene, iCamera, iWidth, iHeight, outTex, iAccel, iHybrid, 0u, 0u, nullptr, DlssMode::Off, false, iOcean, false, iSky, iDecals, iParticles);
  graph.AddTransferPass(
    "ReadbackCopy",
    { Gpu::PassResourceAccess::ReadTexture(outTex, Gpu::ResourceState::TransferSrc) },
    [outTex, readbackBuf]( Gpu::CommandList & ioCmd ) {
      ioCmd.CopyTextureToBuffer(outTex, readbackBuf, 0u);
    });
  graph.Compile();

  const bool execOk = _Device->ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
    graph.Execute(*_Device, ioCmd, true);
  });

  if ( execOk )
  {
    graph.CollectTimestamps(*_Device);
    _LastTimings = graph.GetLastPassTimings();

    oRgba8.resize(byteSize);
    _Device->ReadbackBuffer(readbackBuf, oRgba8.data(), byteSize);
  }

  graph.DestroyTransientResources(*_Device);
  _Device->DestroyBuffer(readbackBuf);
  _Device->DestroyTexture(outTex);
  return execOk;
}

bool DeferredPipeline::RenderToLinearCpuImage(
  GpuScene &                     iScene,
  const DeferredCameraData &     iCamera,
  uint32_t                       iWidth,
  uint32_t                       iHeight,
  std::vector<float> &           oLinearRgba32f,
  const GpuAccelStruct *         iAccel,
  const DeferredHybridSettings * iHybrid,
  OceanSimulation *              iOcean,
  SkyAtmosphere *                iSky,
  DecalSystem *                  iDecals,
  ParticleSystem *               iParticles )
{
  if ( !_Initialized || !_Device || ( _OutputFormat != Gpu::Format::RGBA32Float ) || ( iWidth == 0u ) || ( iHeight == 0u ) )
    return false;

  Gpu::TextureDesc outDesc;
  outDesc._Width     = iWidth;
  outDesc._Height    = iHeight;
  outDesc._Format    = Gpu::Format::RGBA32Float;
  outDesc._Usage     = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::TransferSrc;
  outDesc._DebugName = "DeferredHeadlessLinearOut";
  Gpu::TextureHandle outTex = _Device->CreateTexture(outDesc);
  if ( !outTex.IsValid() )
    return false;

  const size_t floatCount = static_cast<size_t>(iWidth) * static_cast<size_t>(iHeight) * 4u;
  const size_t byteSize   = floatCount * sizeof(float);
  Gpu::BufferDesc readbackDesc;
  readbackDesc._Size        = byteSize;
  readbackDesc._Usage       = Gpu::BufferUsage::TransferDst;
  readbackDesc._MemoryUsage = Gpu::MemoryUsage::GpuToCpu;
  Gpu::BufferHandle readbackBuf = _Device->CreateBuffer(readbackDesc);
  if ( !readbackBuf.IsValid() )
  {
    _Device->DestroyTexture(outTex);
    return false;
  }

  Gpu::RenderGraph graph;
  graph.ImportTexture("FinalOut", outTex, Gpu::ResourceState::Undefined);
  RecordFrame(graph, iScene, iCamera, iWidth, iHeight, outTex, iAccel, iHybrid, 0u, 0u, nullptr, DlssMode::Off, false, iOcean, false, iSky, iDecals, iParticles);
  graph.AddTransferPass(
    "ReadbackCopyLinear",
    { Gpu::PassResourceAccess::ReadTexture(outTex, Gpu::ResourceState::TransferSrc) },
    [outTex, readbackBuf]( Gpu::CommandList & ioCmd ) {
      ioCmd.CopyTextureToBuffer(outTex, readbackBuf, 0u);
    });
  graph.Compile();

  const bool execOk = _Device->ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
    graph.Execute(*_Device, ioCmd, true);
  });

  if ( execOk )
  {
    graph.CollectTimestamps(*_Device);
    _LastTimings = graph.GetLastPassTimings();

    oLinearRgba32f.resize(floatCount);
    _Device->ReadbackBuffer(readbackBuf, oLinearRgba32f.data(), byteSize);
  }

  graph.DestroyTransientResources(*_Device);
  _Device->DestroyBuffer(readbackBuf);
  _Device->DestroyTexture(outTex);
  return execOk;
}

} // namespace RTRT::Render
