#include "RTRT/Render/SkyAtmosphere.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// GPU Struct Layouts (must match Shaders/Slang/Sky/SkyAtmosphereCommon.slang)
// ----------------------------------------------------------------------------

namespace
{

struct alignas(16) SkyAtmosphereGpuParamsCpu
{
  float    _SunDir[3]              = { 0.0f, 1.0f, 0.0f };
  float    _SunIlluminance         = 20.0f;

  float    _SunTint[3]             = { 1.0f, 0.98f, 0.95f };
  float    _SunCosAngularRadius    = 0.99995f;

  float    _RayleighScattering[3]  = { 0.005802f, 0.013558f, 0.033100f };
  float    _RayleighScaleHeightKm  = 8.0f;

  float    _MieScattering[3]       = { 0.003996f, 0.003996f, 0.003996f };
  float    _MieScaleHeightKm       = 1.2f;

  float    _MieAbsorption[3]       = { 0.000440f, 0.000440f, 0.000440f };
  float    _MieAnisotropy          = 0.8f;

  float    _OzoneAbsorption[3]     = { 0.000650f, 0.001881f, 0.000085f };
  float    _OzoneCenterAltitudeKm  = 25.0f;

  float    _GroundAlbedo[3]        = { 0.18f, 0.16f, 0.14f };
  float    _OzoneWidthKm           = 15.0f;

  float    _PlanetRadiusKm         = 6360.0f;
  float    _AtmosphereRadiusKm     = 6460.0f;
  float    _CameraAltitudeKm       = 0.05f;
  float    _WorldUnitScaleKm       = 0.001f;

  float    _MultiScatteringFactor  = 1.0f;
  float    _SkyLuminanceFactor     = 1.0f;
  float    _AerialPerspectiveScale = 1.0f;
  float    _AerialPerspectiveMaxKm = 32.0f;

  uint32_t _TransmittanceLutIdx    = 0xFFFFFFFFu;
  uint32_t _MultiScatLutIdx        = 0xFFFFFFFFu;
  uint32_t _SkyViewLutIdx          = 0xFFFFFFFFu;
  uint32_t _AerialPerspLutIdx      = 0xFFFFFFFFu;

  uint32_t _SkyLightEnvIdx         = 0xFFFFFFFFu;
  uint32_t _SkyLightCdfIdx         = 0xFFFFFFFFu;
  uint32_t _ClampSamplerIdx        = 0u;
  uint32_t _ActiveFlags            = 0u;

  float    _MoonDir[3]             = { 0.0f, -1.0f, 0.0f };
  float    _MoonCosAngularRadius   = 0.99988f;

  float    _MoonTint[3]            = { 0.68f, 0.78f, 1.0f };
  float    _MoonPhase              = 0.55f;

  float    _MoonLightIntensity     = 0.85f;
  float    _StarIntensity          = 1.0f;
  float    _StarTwinkleSpeed       = 1.5f;
  float    _MilkyWayIntensity      = 0.35f;

  float    _SkyTimeSeconds         = 0.0f;
  float    _CloudCoverage          = 0.38f;
  float    _CloudDensity           = 0.85f;
  float    _CloudAltitudeKm        = 2.2f;

  float    _CloudWindOffset[2]     = { 0.0f, 0.0f };
  float    _CloudScale             = 0.14f;
  float    _CirrusCoverage         = 0.25f;

  float    _CloudShadowStrength    = 0.55f;
  float    _FogDensity             = 0.0f;
  float    _FogHeightFalloff       = 0.08f;
  float    _FogBaseHeight          = 0.0f;

  float    _FogTint[3]             = { 1.0f, 1.0f, 1.0f };
  float    _FogStartDistance       = 8.0f;

  float    _FogMaxOpacity          = 0.85f;
  float    _FogSunInscattering     = 0.35f;
  float    _SunShaftIntensity      = 0.35f;
  float    _Pad0                   = 0.0f;
};
static_assert(sizeof(SkyAtmosphereGpuParamsCpu) == 304u, "SkyAtmosphereGpuParamsCpu layout check");

struct alignas(16) AerialPerspCameraGpuCpu
{
  Mat4x4 _InvViewProj = Mat4x4(1.0f);
  float  _CameraPos[3] = { 0.0f, 0.0f, 0.0f };
  float  _Pad0         = 0.0f;
};
static_assert(sizeof(AerialPerspCameraGpuCpu) == 80u, "AerialPerspCameraGpuCpu layout check");

struct SkyLutPush
{
  uint64_t _ParamsAddr = 0u;
};

struct SkyAerialPush
{
  uint64_t _ParamsAddr = 0u;
  uint64_t _CameraAddr = 0u;
};

struct SkyLightBakePush
{
  uint64_t _ParamsAddr     = 0u;
  uint64_t _OutRgba16fAddr = 0u;
  uint64_t _OutWeightsAddr = 0u;
  uint32_t _Width          = SkyAtmosphere::kSkyLightW;
  uint32_t _Height         = SkyAtmosphere::kSkyLightH;
};

struct SkyLightCdfPush
{
  uint64_t _WeightsAddr   = 0u;
  uint64_t _RowPrefixAddr = 0u;
  uint64_t _RowTotalsAddr = 0u;
  uint64_t _OutCdfAddr    = 0u;
  uint32_t _Width         = SkyAtmosphere::kSkyLightW;
  uint32_t _Height        = SkyAtmosphere::kSkyLightH;
};

bool FloatDiff( float iA, float iB, float iEps = 1e-5f )
{
  return std::abs(iA - iB) > iEps;
}

bool Vec3Diff( const Vec3 & iA, const Vec3 & iB, float iEps = 1e-5f )
{
  return FloatDiff(iA.x, iB.x, iEps) || FloatDiff(iA.y, iB.y, iEps) || FloatDiff(iA.z, iB.z, iEps);
}

uint32_t ComputeMipCount( uint32_t iW, uint32_t iH )
{
  uint32_t mips = 1u;
  uint32_t d = std::max(iW, iH);
  while ( d > 1u )
  {
    d >>= 1u;
    ++mips;
  }
  return mips;
}

} // namespace

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------

SkyAtmosphere::~SkyAtmosphere()
{
  Shutdown();
}

bool SkyAtmosphere::Initialize(
  Gpu::Device &        iDevice,
  Gpu::SlangCompiler * iCompiler,
  std::string *        oError )
{
  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "SkyAtmosphere::Initialize failed: Gpu::Device is not initialized.";
    return false;
  }

  Shutdown();
  _Device = &iDevice;

  Gpu::SlangCompiler localCompiler;
  Gpu::SlangCompiler * compiler = iCompiler;
  if ( !compiler )
  {
    if ( !localCompiler.Initialize(oError) )
      return false;
    compiler = &localCompiler;
  }

  const std::vector<std::string> searchPaths = { "Shaders/Slang/Sky", "Shaders/Slang/Core" };

  auto buildFullscreenPipe = [&](
    const std::string &   iPath,
    uint32_t              iPushSize,
    bool                  iUseBindless,
    const char *          iDebugName,
    Gpu::PipelineHandle & oPipe ) -> bool
  {
    const auto vs = compiler->CompileFile(iPath, "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    if ( !vs._Success )
    {
      if ( oError )
        *oError = std::string("SkyAtmosphere: ") + iPath + " VS compile failed: " + vs._Diagnostics;
      return false;
    }
    const auto fs = compiler->CompileFile(iPath, "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !fs._Success )
    {
      if ( oError )
        *oError = std::string("SkyAtmosphere: ") + iPath + " FS compile failed: " + fs._Diagnostics;
      return false;
    }

    Gpu::GraphicsPipelineDesc desc;
    desc._VertexShader     = vs.ToShaderBlob();
    desc._FragmentShader   = fs.ToShaderBlob();
    desc._ColorFormats     = { Gpu::Format::RGBA16Float };
    desc._DepthFormat      = Gpu::Format::Undefined;
    desc._DepthTestEnable  = false;
    desc._DepthWriteEnable = false;
    desc._CullMode         = Gpu::CullMode::None;
    desc._PushConstantSize = iPushSize;
    desc._UseBindlessSet   = iUseBindless;
    desc._DebugName        = iDebugName;
    oPipe = _Device->CreateGraphicsPipeline(desc, oError);
    return oPipe.IsValid();
  };

  auto buildComputePipe = [&](
    const std::string &   iPath,
    const std::string &   iEntry,
    uint32_t              iPushSize,
    bool                  iUseBindless,
    const char *          iDebugName,
    Gpu::PipelineHandle & oPipe ) -> bool
  {
    const auto cs = compiler->CompileFile(iPath, iEntry, Gpu::ShaderStage::Compute, searchPaths);
    if ( !cs._Success )
    {
      if ( oError )
        *oError = std::string("SkyAtmosphere: ") + iPath + " (" + iEntry + ") CS compile failed: " + cs._Diagnostics;
      return false;
    }

    Gpu::ComputePipelineDesc desc;
    desc._Shader           = cs.ToShaderBlob();
    desc._PushConstantSize = iPushSize;
    desc._UseBindlessSet   = iUseBindless;
    desc._DebugName        = iDebugName;
    oPipe = _Device->CreateComputePipeline(desc, oError);
    return oPipe.IsValid();
  };

  if ( !buildFullscreenPipe("Shaders/Slang/Sky/SkyTransmittanceLut.slang", sizeof(SkyLutPush), false, "Sky_TransmittanceLut", _TransmittancePipe)
    || !buildFullscreenPipe("Shaders/Slang/Sky/SkyMultiScatLut.slang", sizeof(SkyLutPush), true, "Sky_MultiScatLut", _MultiScatPipe)
    || !buildFullscreenPipe("Shaders/Slang/Sky/SkyViewLut.slang", sizeof(SkyLutPush), true, "Sky_SkyViewLut", _SkyViewPipe)
    || !buildFullscreenPipe("Shaders/Slang/Sky/SkyAerialPerspectiveLut.slang", sizeof(SkyAerialPush), true, "Sky_AerialPerspLut", _AerialPerspPipe)
    || !buildComputePipe("Shaders/Slang/Sky/SkyLightBake.slang", "CSMain", sizeof(SkyLightBakePush), true, "Sky_LightBake", _SkyLightBakePipe)
    || !buildComputePipe("Shaders/Slang/Sky/SkyLightCdfBuild.slang", "CSRowPrefixSum", sizeof(SkyLightCdfPush), false, "Sky_CdfRowPrefix", _CdfRowPrefixPipe)
    || !buildComputePipe("Shaders/Slang/Sky/SkyLightCdfBuild.slang", "CSFinalizeCdf", sizeof(SkyLightCdfPush), false, "Sky_CdfFinalize", _CdfFinalizePipe) )
  {
    Shutdown();
    return false;
  }

  // Samplers
  {
    Gpu::SamplerDesc clampDesc;
    clampDesc._MinFilter = Gpu::FilterMode::Linear;
    clampDesc._MagFilter = Gpu::FilterMode::Linear;
    clampDesc._MipFilter = Gpu::FilterMode::Linear;
    clampDesc._AddressU  = Gpu::AddressMode::ClampToEdge;
    clampDesc._AddressV  = Gpu::AddressMode::ClampToEdge;
    clampDesc._AddressW  = Gpu::AddressMode::ClampToEdge;
    clampDesc._DebugName = "Sky_ClampLinearSampler";
    _ClampLinearSampler  = _Device->CreateSampler(clampDesc);

    Gpu::SamplerDesc envDesc = clampDesc;
    envDesc._AddressU  = Gpu::AddressMode::Repeat;
    envDesc._AddressV  = Gpu::AddressMode::ClampToEdge;
    envDesc._DebugName = "Sky_EnvRepeatSampler";
    _EnvRepeatSampler  = _Device->CreateSampler(envDesc);
  }

  // LUT textures
  auto createLutTex = [&]( uint32_t iW, uint32_t iH, Gpu::Format iFmt, uint32_t iMips, Gpu::TextureUsage iUsage, const char * iName )
  {
    Gpu::TextureDesc td;
    td._Width     = iW;
    td._Height    = iH;
    td._MipLevels = iMips;
    td._Format    = iFmt;
    td._Usage     = iUsage;
    td._DebugName = iName;
    return _Device->CreateTexture(td);
  };

  const Gpu::TextureUsage lutUsage =
    Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::Sampled | Gpu::TextureUsage::TransferSrc;

  _TransmittanceLutTex = createLutTex(kTransmittanceW, kTransmittanceH, Gpu::Format::RGBA16Float, 1u, lutUsage, "Sky_TransmittanceLut");
  _MultiScatLutTex     = createLutTex(kMultiScatRes, kMultiScatRes, Gpu::Format::RGBA16Float, 1u, lutUsage, "Sky_MultiScatLut");
  _SkyViewLutTex       = createLutTex(kSkyViewW, kSkyViewH, Gpu::Format::RGBA16Float, 1u, lutUsage, "Sky_SkyViewLut");
  _AerialPerspLutTex   = createLutTex(kAerialAtlasW, kAerialAtlasH, Gpu::Format::RGBA16Float, 1u, lutUsage, "Sky_AerialPerspLut");

  const uint32_t skyLightMips = ComputeMipCount(kSkyLightW, kSkyLightH);
  _SkyLightEnvTex = createLutTex(
    kSkyLightW, kSkyLightH, Gpu::Format::RGBA16Float, skyLightMips,
    Gpu::TextureUsage::Sampled | Gpu::TextureUsage::TransferDst | Gpu::TextureUsage::TransferSrc,
    "Sky_SkyLightEnv");

  _SkyLightCdfTex = createLutTex(
    kSkyLightW, kSkyLightH, Gpu::Format::R32Float, 1u,
    Gpu::TextureUsage::Sampled | Gpu::TextureUsage::TransferDst | Gpu::TextureUsage::TransferSrc,
    "Sky_SkyLightCdf");

  // Ring-buffered GPU params
  const Gpu::BufferUsage paramUsage = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress;
  for ( uint32_t i = 0u; i < kParamRingSize; ++i )
  {
    Gpu::BufferDesc pDesc;
    pDesc._Size        = sizeof(SkyAtmosphereGpuParamsCpu);
    pDesc._Usage       = paramUsage;
    pDesc._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
    pDesc._DebugName   = "Sky_ParamsBuf";
    _ParamsBuffers[i]  = _Device->CreateBuffer(pDesc);

    Gpu::BufferDesc cDesc;
    cDesc._Size          = sizeof(AerialPerspCameraGpuCpu);
    cDesc._Usage         = paramUsage;
    cDesc._MemoryUsage   = Gpu::MemoryUsage::CpuToGpu;
    cDesc._DebugName     = "Sky_AerialCamBuf";
    _AerialCamBuffers[i] = _Device->CreateBuffer(cDesc);
  }

  // SkyLight & CDF scratch buffers
  const uint64_t skyLightPixels = static_cast<uint64_t>(kSkyLightW) * static_cast<uint64_t>(kSkyLightH);
  const Gpu::BufferUsage gpuBufUsage =
    Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferSrc;

  auto createGpuBuf = [&]( uint64_t iSize, const char * iName )
  {
    Gpu::BufferDesc bd;
    bd._Size        = iSize;
    bd._Usage       = gpuBufUsage;
    bd._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
    bd._DebugName   = iName;
    return _Device->CreateBuffer(bd);
  };

  _SkyLightRgba16Buf    = createGpuBuf(skyLightPixels * 8u, "Sky_LightRgba16Staging");
  _SkyLightWeightsBuf   = createGpuBuf(skyLightPixels * sizeof(float), "Sky_LightWeights");
  _SkyLightRowPrefixBuf = createGpuBuf(skyLightPixels * sizeof(float), "Sky_LightRowPrefix");
  _SkyLightRowTotalsBuf = createGpuBuf(static_cast<uint64_t>(kSkyLightH) * sizeof(float), "Sky_LightRowTotals");
  _SkyLightCdfBuf       = createGpuBuf(skyLightPixels * sizeof(float), "Sky_LightCdfStaging");

  if ( !_TransmittanceLutTex.IsValid() || !_MultiScatLutTex.IsValid() || !_SkyViewLutTex.IsValid()
    || !_AerialPerspLutTex.IsValid() || !_SkyLightEnvTex.IsValid() || !_SkyLightCdfTex.IsValid()
    || !_SkyLightRgba16Buf.IsValid() || !_SkyLightCdfBuf.IsValid() )
  {
    if ( oError )
      *oError = "SkyAtmosphere::Initialize failed to allocate GPU textures or buffers.";
    Shutdown();
    return false;
  }

  _Initialized  = true;
  _Active       = false;
  _HasValidLuts = false;
  _Version      = 0u;
  return true;
}

void SkyAtmosphere::Shutdown()
{
  if ( _Device && _Device->IsInitialized() )
  {
    auto destroyPipe = [&]( Gpu::PipelineHandle & ioH ) { if ( ioH.IsValid() ) { _Device->DestroyPipeline(ioH); ioH = Gpu::PipelineHandle::Invalid(); } };
    auto destroyTex  = [&]( Gpu::TextureHandle & ioH )  { if ( ioH.IsValid() ) { _Device->DestroyTexture(ioH);  ioH = Gpu::TextureHandle::Invalid(); } };
    auto destroyBuf  = [&]( Gpu::BufferHandle & ioH )   { if ( ioH.IsValid() ) { _Device->DestroyBuffer(ioH);   ioH = Gpu::BufferHandle::Invalid(); } };
    auto destroySamp = [&]( Gpu::SamplerHandle & ioH )  { if ( ioH.IsValid() ) { _Device->DestroySampler(ioH);  ioH = Gpu::SamplerHandle::Invalid(); } };

    destroyPipe(_TransmittancePipe);
    destroyPipe(_MultiScatPipe);
    destroyPipe(_SkyViewPipe);
    destroyPipe(_AerialPerspPipe);
    destroyPipe(_SkyLightBakePipe);
    destroyPipe(_CdfRowPrefixPipe);
    destroyPipe(_CdfFinalizePipe);

    destroyTex(_TransmittanceLutTex);
    destroyTex(_MultiScatLutTex);
    destroyTex(_SkyViewLutTex);
    destroyTex(_AerialPerspLutTex);
    destroyTex(_SkyLightEnvTex);
    destroyTex(_SkyLightCdfTex);

    for ( uint32_t i = 0u; i < kParamRingSize; ++i )
    {
      destroyBuf(_ParamsBuffers[i]);
      destroyBuf(_AerialCamBuffers[i]);
    }
    destroyBuf(_SkyLightRgba16Buf);
    destroyBuf(_SkyLightWeightsBuf);
    destroyBuf(_SkyLightRowPrefixBuf);
    destroyBuf(_SkyLightRowTotalsBuf);
    destroyBuf(_SkyLightCdfBuf);

    destroySamp(_ClampLinearSampler);
    destroySamp(_EnvRepeatSampler);
  }

  _Device               = nullptr;
  _Initialized          = false;
  _Active               = false;
  _HasValidLuts         = false;
  _LastParamsAddr       = 0u;
  _CachedAltKm          = -1.0f;
  _LastIblWindOffset    = Vec2(0.0f, 0.0f);
  _LastSunShaftsEnabled = false;
}

// ----------------------------------------------------------------------------
// Dirty Checks
// ----------------------------------------------------------------------------

bool SkyAtmosphere::NeedsAtmosphereRebuild( const SkyAtmosphereSettings & iS ) const
{
  if ( !_HasValidLuts )
    return true;
  const auto & c = _CachedSettings;
  return FloatDiff(iS._PlanetRadiusKm, c._PlanetRadiusKm)
    || FloatDiff(iS._AtmosphereHeightKm, c._AtmosphereHeightKm)
    || Vec3Diff(iS._GroundAlbedo, c._GroundAlbedo)
    || Vec3Diff(iS._RayleighScattering, c._RayleighScattering, 1e-6f)
    || FloatDiff(iS._RayleighScaleHeightKm, c._RayleighScaleHeightKm)
    || Vec3Diff(iS._MieScattering, c._MieScattering, 1e-6f)
    || Vec3Diff(iS._MieAbsorption, c._MieAbsorption, 1e-6f)
    || FloatDiff(iS._MieAnisotropy, c._MieAnisotropy)
    || FloatDiff(iS._MieScaleHeightKm, c._MieScaleHeightKm)
    || Vec3Diff(iS._OzoneAbsorption, c._OzoneAbsorption, 1e-6f)
    || FloatDiff(iS._OzoneCenterAltitudeKm, c._OzoneCenterAltitudeKm)
    || FloatDiff(iS._OzoneWidthKm, c._OzoneWidthKm);
}

bool SkyAtmosphere::NeedsSunOrAltRebuild( const SkyAtmosphereSettings & iS, const Vec3 & iSunDir, float iAltKm ) const
{
  if ( !_HasValidLuts )
    return true;
  const auto & c = _CachedSettings;
  return Vec3Diff(iSunDir, _CachedSunDir, 1e-4f)
    || FloatDiff(iAltKm, _CachedAltKm, 0.005f)
    || FloatDiff(iS._SunIlluminance, c._SunIlluminance, 1e-3f)
    || Vec3Diff(iS._SunTint, c._SunTint, 1e-4f)
    || FloatDiff(iS._MultiScatteringFactor, c._MultiScatteringFactor, 1e-4f)
    || FloatDiff(iS._SkyLuminanceFactor, c._SkyLuminanceFactor, 1e-4f);
}

bool SkyAtmosphere::NeedsSkyLightIblRebuild(
  const SkyAtmosphereSettings & iS,
  const Vec3 &                  iMoonDir,
  const Vec2 &                  iWindOffset ) const
{
  if ( !_HasValidLuts )
    return true;
  const auto & c = _CachedSettings;

  if ( iS._NightEnabled != c._NightEnabled )
    return true;
  if ( iS._NightEnabled )
  {
    if ( Vec3Diff(iMoonDir, _CachedMoonDir, 1e-3f)
      || FloatDiff(iS._StarIntensity, c._StarIntensity, 1e-3f)
      || FloatDiff(iS._MilkyWayIntensity, c._MilkyWayIntensity, 1e-3f)
      || FloatDiff(iS._MoonPhase, c._MoonPhase, 1e-3f)
      || FloatDiff(iS._MoonLightIntensity, c._MoonLightIntensity, 1e-3f)
      || Vec3Diff(iS._MoonTint, c._MoonTint, 1e-3f) )
      return true;
  }

  if ( iS._CloudsEnabled != c._CloudsEnabled )
    return true;
  if ( iS._CloudsEnabled )
  {
    if ( FloatDiff(iS._CloudCoverage, c._CloudCoverage, 1e-3f)
      || FloatDiff(iS._CloudDensity, c._CloudDensity, 1e-3f)
      || FloatDiff(iS._CloudAltitudeKm, c._CloudAltitudeKm, 1e-2f)
      || FloatDiff(iS._CloudScale, c._CloudScale, 1e-4f)
      || FloatDiff(iS._CirrusCoverage, c._CirrusCoverage, 1e-3f)
      || ( glm::length(iWindOffset - _LastIblWindOffset) >= 0.5f ) )
      return true;
  }

  return false;
}

// ----------------------------------------------------------------------------
// Per-Frame RenderGraph Update
// ----------------------------------------------------------------------------

bool SkyAtmosphere::RecordUpdate(
  Gpu::RenderGraph &            ioGraph,
  const SkyAtmosphereSettings & iSettings,
  const Mat4x4 &                iInvViewProj,
  const Vec3 &                  iCameraPos,
  bool                          iForceRebuild )
{
  if ( !_Initialized )
    return false;

  if ( !iSettings.IsAtmosphereActive() )
  {
    _Active = false;
    return false;
  }

  const Vec3  sunDir  = ComputeSunDirection(iSettings);
  const Vec3  moonDir = ComputeMoonDirection(iSettings);
  const float altKm   = std::max(iSettings._CameraAltitudeOffsetKm + iCameraPos.y * iSettings._WorldUnitScaleKm, 0.001f);
  const float planetR = std::max(iSettings._PlanetRadiusKm, 100.0f);
  const float atmoR   = planetR + std::max(iSettings._AtmosphereHeightKm, 1.0f);

  constexpr float kDeg2Rad = 3.14159265358979323846f / 180.0f;
  const float windRad    = iSettings._CloudWindDirectionDeg * kDeg2Rad;
  const Vec2  windOffset = Vec2(std::cos(windRad), std::sin(windRad)) * ( iSettings._SkyTimeSeconds * iSettings._CloudWindSpeed );

  const Light domLight = BuildAtmosphereSunLight(iSettings, iCameraPos.y);
  _LastDominantLightDir   = ( glm::length(domLight._Pos) > 1e-5f ) ? glm::normalize(domLight._Pos) : sunDir;
  _LastDominantLightColor = glm::max(domLight._Emission * domLight._Intensity, Vec3(0.0f));
  _LastSunShaftIntensity  = std::max(iSettings._SunShaftIntensity, 0.0f);
  _LastSunShaftDecay      = std::clamp(iSettings._SunShaftDecay, 0.5f, 0.999f);
  _LastSunShaftDensity    = std::clamp(iSettings._SunShaftDensity, 0.05f, 4.0f);
  _LastSunShaftsEnabled   = iSettings._SunShaftsEnabled && ( _LastSunShaftIntensity > 1e-4f ) && ( glm::length(_LastDominantLightColor) > 1e-4f );

  const bool rebuildAtmo    = iForceRebuild || NeedsAtmosphereRebuild(iSettings);
  const bool rebuildSkyView = rebuildAtmo || NeedsSunOrAltRebuild(iSettings, sunDir, altKm);
  const bool rebuildIbl     = rebuildSkyView || NeedsSkyLightIblRebuild(iSettings, moonDir, windOffset);

  const uint32_t slot = _ParamRingIndex;
  _ParamRingIndex = ( _ParamRingIndex + 1u ) % kParamRingSize;

  SkyAtmosphereGpuParamsCpu gpuParams;
  gpuParams._SunDir[0]              = sunDir.x;
  gpuParams._SunDir[1]              = sunDir.y;
  gpuParams._SunDir[2]              = sunDir.z;
  gpuParams._SunIlluminance         = std::max(iSettings._SunIlluminance, 0.0f);
  gpuParams._SunTint[0]             = iSettings._SunTint.x;
  gpuParams._SunTint[1]             = iSettings._SunTint.y;
  gpuParams._SunTint[2]             = iSettings._SunTint.z;
  const float sunRad                = std::clamp(iSettings._SunAngularRadiusDeg, 0.05f, 10.0f) * kDeg2Rad;
  gpuParams._SunCosAngularRadius    = std::cos(sunRad);

  gpuParams._RayleighScattering[0]  = iSettings._RayleighScattering.x;
  gpuParams._RayleighScattering[1]  = iSettings._RayleighScattering.y;
  gpuParams._RayleighScattering[2]  = iSettings._RayleighScattering.z;
  gpuParams._RayleighScaleHeightKm  = std::max(iSettings._RayleighScaleHeightKm, 0.1f);

  gpuParams._MieScattering[0]       = iSettings._MieScattering.x;
  gpuParams._MieScattering[1]       = iSettings._MieScattering.y;
  gpuParams._MieScattering[2]       = iSettings._MieScattering.z;
  gpuParams._MieScaleHeightKm       = std::max(iSettings._MieScaleHeightKm, 0.05f);

  gpuParams._MieAbsorption[0]       = iSettings._MieAbsorption.x;
  gpuParams._MieAbsorption[1]       = iSettings._MieAbsorption.y;
  gpuParams._MieAbsorption[2]       = iSettings._MieAbsorption.z;
  gpuParams._MieAnisotropy          = std::clamp(iSettings._MieAnisotropy, -0.99f, 0.99f);

  gpuParams._OzoneAbsorption[0]     = iSettings._OzoneAbsorption.x;
  gpuParams._OzoneAbsorption[1]     = iSettings._OzoneAbsorption.y;
  gpuParams._OzoneAbsorption[2]     = iSettings._OzoneAbsorption.z;
  gpuParams._OzoneCenterAltitudeKm  = iSettings._OzoneCenterAltitudeKm;

  gpuParams._GroundAlbedo[0]        = iSettings._GroundAlbedo.x;
  gpuParams._GroundAlbedo[1]        = iSettings._GroundAlbedo.y;
  gpuParams._GroundAlbedo[2]        = iSettings._GroundAlbedo.z;
  gpuParams._OzoneWidthKm           = std::max(iSettings._OzoneWidthKm, 0.1f);

  gpuParams._PlanetRadiusKm         = planetR;
  gpuParams._AtmosphereRadiusKm     = atmoR;
  gpuParams._CameraAltitudeKm       = altKm;
  gpuParams._WorldUnitScaleKm       = std::max(iSettings._WorldUnitScaleKm, 1e-6f);

  gpuParams._MultiScatteringFactor  = std::max(iSettings._MultiScatteringFactor, 0.0f);
  gpuParams._SkyLuminanceFactor     = std::max(iSettings._SkyLuminanceFactor, 0.0f);
  gpuParams._AerialPerspectiveScale = std::max(iSettings._AerialPerspectiveScale, 0.0f);
  gpuParams._AerialPerspectiveMaxKm = std::max(iSettings._AerialPerspectiveMaxKm, 0.1f);

  gpuParams._TransmittanceLutIdx    = _Device->GetBindlessTextureIndex(_TransmittanceLutTex);
  gpuParams._MultiScatLutIdx        = _Device->GetBindlessTextureIndex(_MultiScatLutTex);
  gpuParams._SkyViewLutIdx          = _Device->GetBindlessTextureIndex(_SkyViewLutTex);
  gpuParams._AerialPerspLutIdx      = _Device->GetBindlessTextureIndex(_AerialPerspLutTex);
  gpuParams._SkyLightEnvIdx         = _Device->GetBindlessTextureIndex(_SkyLightEnvTex);
  gpuParams._SkyLightCdfIdx         = _Device->GetBindlessTextureIndex(_SkyLightCdfTex);
  gpuParams._ClampSamplerIdx        = _Device->GetBindlessSamplerIndex(_ClampLinearSampler);

  const bool cloudsActive       = iSettings._CloudsEnabled
    && ( ( ( iSettings._CloudCoverage > 1e-3f ) && ( iSettings._CloudDensity > 1e-3f ) ) || ( iSettings._CirrusCoverage > 1e-3f ) );
  const bool cloudShadowsActive = iSettings._CloudsEnabled && ( iSettings._CloudShadowStrength > 1e-3f ) && ( iSettings._CloudCoverage > 1e-3f );
  const bool fogActive          = iSettings._FogEnabled && ( iSettings._FogDensity > 1e-6f );

  gpuParams._ActiveFlags = 1u
    | ( ( iSettings._AerialPerspectiveScale > 1e-4f ) ? ( 1u << 1u ) : 0u )
    | ( iSettings._NightEnabled ? ( 1u << 2u ) : 0u )
    | ( cloudsActive ? ( 1u << 3u ) : 0u )
    | ( cloudShadowsActive ? ( 1u << 4u ) : 0u )
    | ( fogActive ? ( 1u << 5u ) : 0u )
    | ( _LastSunShaftsEnabled ? ( 1u << 6u ) : 0u );

  gpuParams._MoonDir[0]             = moonDir.x;
  gpuParams._MoonDir[1]             = moonDir.y;
  gpuParams._MoonDir[2]             = moonDir.z;
  gpuParams._MoonCosAngularRadius   = std::cos(std::clamp(iSettings._MoonAngularRadiusDeg, 0.05f, 10.0f) * kDeg2Rad);

  gpuParams._MoonTint[0]            = iSettings._MoonTint.x;
  gpuParams._MoonTint[1]            = iSettings._MoonTint.y;
  gpuParams._MoonTint[2]            = iSettings._MoonTint.z;
  gpuParams._MoonPhase              = std::clamp(iSettings._MoonPhase, 0.0f, 1.0f);

  gpuParams._MoonLightIntensity     = std::max(iSettings._MoonLightIntensity, 0.0f);
  gpuParams._StarIntensity          = std::max(iSettings._StarIntensity, 0.0f);
  gpuParams._StarTwinkleSpeed       = std::max(iSettings._StarTwinkleSpeed, 0.0f);
  gpuParams._MilkyWayIntensity      = std::max(iSettings._MilkyWayIntensity, 0.0f);

  gpuParams._SkyTimeSeconds         = iSettings._SkyTimeSeconds;
  gpuParams._CloudCoverage          = std::clamp(iSettings._CloudCoverage, 0.0f, 1.0f);
  gpuParams._CloudDensity           = std::max(iSettings._CloudDensity, 0.0f);
  gpuParams._CloudAltitudeKm        = std::max(iSettings._CloudAltitudeKm, 0.3f);

  gpuParams._CloudWindOffset[0]     = windOffset.x;
  gpuParams._CloudWindOffset[1]     = windOffset.y;
  gpuParams._CloudScale             = std::max(iSettings._CloudScale, 1e-4f);
  gpuParams._CirrusCoverage         = std::clamp(iSettings._CirrusCoverage, 0.0f, 1.0f);

  gpuParams._CloudShadowStrength    = std::clamp(iSettings._CloudShadowStrength, 0.0f, 1.0f);
  gpuParams._FogDensity             = std::max(iSettings._FogDensity, 0.0f);
  gpuParams._FogHeightFalloff       = std::max(iSettings._FogHeightFalloff, 1e-4f);
  gpuParams._FogBaseHeight          = iSettings._FogBaseHeight;

  gpuParams._FogTint[0]             = iSettings._FogTint.x;
  gpuParams._FogTint[1]             = iSettings._FogTint.y;
  gpuParams._FogTint[2]             = iSettings._FogTint.z;
  gpuParams._FogStartDistance       = std::max(iSettings._FogStartDistance, 0.0f);

  gpuParams._FogMaxOpacity          = std::clamp(iSettings._FogMaxOpacity, 0.0f, 1.0f);
  gpuParams._FogSunInscattering     = std::max(iSettings._FogSunInscattering, 0.0f);
  gpuParams._SunShaftIntensity      = _LastSunShaftIntensity;
  gpuParams._Pad0                   = 0.0f;

  _Device->UploadBuffer(_ParamsBuffers[slot], &gpuParams, sizeof(gpuParams));
  _LastParamsAddr = _Device->GetBufferDeviceAddress(_ParamsBuffers[slot]);

  AerialPerspCameraGpuCpu aerialCam;
  aerialCam._InvViewProj  = iInvViewProj;
  aerialCam._CameraPos[0] = iCameraPos.x;
  aerialCam._CameraPos[1] = iCameraPos.y;
  aerialCam._CameraPos[2] = iCameraPos.z;
  _Device->UploadBuffer(_AerialCamBuffers[slot], &aerialCam, sizeof(aerialCam));
  const uint64_t aerialCamAddr = _Device->GetBufferDeviceAddress(_AerialCamBuffers[slot]);

  const uint64_t paramsAddr = _LastParamsAddr;

  const Gpu::ResourceState lutInitState = _HasValidLuts ? Gpu::ResourceState::ShaderRead : Gpu::ResourceState::Undefined;
  ioGraph.ImportTexture("Sky_TransmittanceLut", _TransmittanceLutTex, lutInitState);
  ioGraph.ImportTexture("Sky_MultiScatLut",     _MultiScatLutTex,     lutInitState);
  ioGraph.ImportTexture("Sky_SkyViewLut",       _SkyViewLutTex,       lutInitState);
  ioGraph.ImportTexture("Sky_AerialPerspLut",   _AerialPerspLutTex,   lutInitState);
  ioGraph.ImportTexture("Sky_SkyLightEnv",      _SkyLightEnvTex,      lutInitState);
  ioGraph.ImportTexture("Sky_SkyLightCdf",      _SkyLightCdfTex,      lutInitState);

  ioGraph.ImportBuffer("Sky_LightRgba16Staging", _SkyLightRgba16Buf,    Gpu::ResourceState::General);
  ioGraph.ImportBuffer("Sky_LightWeights",       _SkyLightWeightsBuf,   Gpu::ResourceState::General);
  ioGraph.ImportBuffer("Sky_LightRowPrefix",     _SkyLightRowPrefixBuf, Gpu::ResourceState::General);
  ioGraph.ImportBuffer("Sky_LightRowTotals",     _SkyLightRowTotalsBuf, Gpu::ResourceState::General);
  ioGraph.ImportBuffer("Sky_LightCdfStaging",    _SkyLightCdfBuf,       Gpu::ResourceState::General);

  // 1 & 2. Transmittance + Multi-Scattering LUTs (only when atmosphere params change)
  if ( rebuildAtmo )
  {
    ioGraph.AddGraphicsPass("Sky_TransmittanceLut",
      {
        Gpu::PassResourceAccess::WriteTexture(_TransmittanceLutTex, Gpu::ResourceState::ColorAttachment)
      },
      [this, paramsAddr]( Gpu::CommandList & ioCmd )
      {
        Gpu::RenderPassColorAttachment att;
        att._Texture = _TransmittanceLutTex;
        att._LoadOp  = Gpu::LoadOp::DontCare;
        att._StoreOp = Gpu::StoreOp::Store;
        ioCmd.BeginRendering(kTransmittanceW, kTransmittanceH, { att }, nullptr);
        ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(kTransmittanceW), static_cast<float>(kTransmittanceH));
        ioCmd.SetScissor(0, 0, kTransmittanceW, kTransmittanceH);
        ioCmd.BindPipeline(_TransmittancePipe);
        SkyLutPush push{ paramsAddr };
        ioCmd.PushConstants(_TransmittancePipe, &push, sizeof(push));
        ioCmd.Draw(3u, 1u, 0u, 0u);
        ioCmd.EndRendering();
      });

    ioGraph.AddGraphicsPass("Sky_MultiScatLut",
      {
        Gpu::PassResourceAccess::ReadTexture(_TransmittanceLutTex, Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::WriteTexture(_MultiScatLutTex, Gpu::ResourceState::ColorAttachment)
      },
      [this, paramsAddr]( Gpu::CommandList & ioCmd )
      {
        Gpu::RenderPassColorAttachment att;
        att._Texture = _MultiScatLutTex;
        att._LoadOp  = Gpu::LoadOp::DontCare;
        att._StoreOp = Gpu::StoreOp::Store;
        ioCmd.BeginRendering(kMultiScatRes, kMultiScatRes, { att }, nullptr);
        ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(kMultiScatRes), static_cast<float>(kMultiScatRes));
        ioCmd.SetScissor(0, 0, kMultiScatRes, kMultiScatRes);
        ioCmd.BindPipeline(_MultiScatPipe);
        ioCmd.BindBindlessSet(_MultiScatPipe, 0u);
        SkyLutPush push{ paramsAddr };
        ioCmd.PushConstants(_MultiScatPipe, &push, sizeof(push));
        ioCmd.Draw(3u, 1u, 0u, 0u);
        ioCmd.EndRendering();
      });
  }

  // 3. Sky-View LUT (when sun/alt/atmo changes)
  if ( rebuildSkyView )
  {
    ioGraph.AddGraphicsPass("Sky_SkyViewLut",
      {
        Gpu::PassResourceAccess::ReadTexture(_TransmittanceLutTex, Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::ReadTexture(_MultiScatLutTex, Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::WriteTexture(_SkyViewLutTex, Gpu::ResourceState::ColorAttachment)
      },
      [this, paramsAddr]( Gpu::CommandList & ioCmd )
      {
        Gpu::RenderPassColorAttachment att;
        att._Texture = _SkyViewLutTex;
        att._LoadOp  = Gpu::LoadOp::DontCare;
        att._StoreOp = Gpu::StoreOp::Store;
        ioCmd.BeginRendering(kSkyViewW, kSkyViewH, { att }, nullptr);
        ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(kSkyViewW), static_cast<float>(kSkyViewH));
        ioCmd.SetScissor(0, 0, kSkyViewW, kSkyViewH);
        ioCmd.BindPipeline(_SkyViewPipe);
        ioCmd.BindBindlessSet(_SkyViewPipe, 0u);
        SkyLutPush push{ paramsAddr };
        ioCmd.PushConstants(_SkyViewPipe, &push, sizeof(push));
        ioCmd.Draw(3u, 1u, 0u, 0u);
        ioCmd.EndRendering();
      });
  }

  // 5 & 6. Dynamic SkyLight Equirect Bake + Mips + CDF (also rebuilt when night/cloud params or throttled wind change)
  if ( rebuildIbl )
  {
    const uint64_t rgba16Addr    = _Device->GetBufferDeviceAddress(_SkyLightRgba16Buf);
    const uint64_t weightsAddr   = _Device->GetBufferDeviceAddress(_SkyLightWeightsBuf);
    const uint64_t rowPrefixAddr = _Device->GetBufferDeviceAddress(_SkyLightRowPrefixBuf);
    const uint64_t rowTotalsAddr = _Device->GetBufferDeviceAddress(_SkyLightRowTotalsBuf);
    const uint64_t cdfAddr       = _Device->GetBufferDeviceAddress(_SkyLightCdfBuf);

    ioGraph.AddComputePass("Sky_SkyLightBake",
      {
        Gpu::PassResourceAccess::ReadTexture(_TransmittanceLutTex, Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::ReadTexture(_SkyViewLutTex, Gpu::ResourceState::ShaderRead),
        Gpu::PassResourceAccess::WriteBuffer(_SkyLightRgba16Buf, Gpu::ResourceState::StorageReadWrite),
        Gpu::PassResourceAccess::WriteBuffer(_SkyLightWeightsBuf, Gpu::ResourceState::StorageReadWrite)
      },
      [this, paramsAddr, rgba16Addr, weightsAddr]( Gpu::CommandList & ioCmd )
      {
        ioCmd.BindPipeline(_SkyLightBakePipe);
        ioCmd.BindBindlessSet(_SkyLightBakePipe, 0u);
        SkyLightBakePush push{ paramsAddr, rgba16Addr, weightsAddr, kSkyLightW, kSkyLightH };
        ioCmd.PushConstants(_SkyLightBakePipe, &push, sizeof(push));
        ioCmd.Dispatch((kSkyLightW + 7u) / 8u, (kSkyLightH + 7u) / 8u, 1u);
      });

    ioGraph.AddTransferPass("Sky_SkyLightUploadMips",
      {
        Gpu::PassResourceAccess::ReadBuffer(_SkyLightRgba16Buf, Gpu::ResourceState::TransferSrc),
        Gpu::PassResourceAccess::WriteTexture(_SkyLightEnvTex, Gpu::ResourceState::TransferDst)
      },
      [this]( Gpu::CommandList & ioCmd )
      {
        ioCmd.CopyBufferToTexture(_SkyLightRgba16Buf, _SkyLightEnvTex, 0u);
        ioCmd.GenerateMipmaps(_SkyLightEnvTex);
      });

    ioGraph.AddComputePass("Sky_SkyLightCdf",
      {
        Gpu::PassResourceAccess::ReadBuffer(_SkyLightWeightsBuf, Gpu::ResourceState::StorageReadWrite),
        Gpu::PassResourceAccess::WriteBuffer(_SkyLightRowPrefixBuf, Gpu::ResourceState::StorageReadWrite),
        Gpu::PassResourceAccess::WriteBuffer(_SkyLightRowTotalsBuf, Gpu::ResourceState::StorageReadWrite),
        Gpu::PassResourceAccess::WriteBuffer(_SkyLightCdfBuf, Gpu::ResourceState::StorageReadWrite)
      },
      [this, weightsAddr, rowPrefixAddr, rowTotalsAddr, cdfAddr]( Gpu::CommandList & ioCmd )
      {
        SkyLightCdfPush push{ weightsAddr, rowPrefixAddr, rowTotalsAddr, cdfAddr, kSkyLightW, kSkyLightH };

        ioCmd.BindPipeline(_CdfRowPrefixPipe);
        ioCmd.PushConstants(_CdfRowPrefixPipe, &push, sizeof(push));
        ioCmd.Dispatch((kSkyLightH + 63u) / 64u, 1u, 1u);

        ioCmd.Barrier(_SkyLightRowPrefixBuf, Gpu::ResourceState::StorageReadWrite, Gpu::ResourceState::StorageReadWrite);
        ioCmd.Barrier(_SkyLightRowTotalsBuf, Gpu::ResourceState::StorageReadWrite, Gpu::ResourceState::StorageReadWrite);

        ioCmd.BindPipeline(_CdfFinalizePipe);
        ioCmd.PushConstants(_CdfFinalizePipe, &push, sizeof(push));
        ioCmd.Dispatch((kSkyLightW + 7u) / 8u, (kSkyLightH + 7u) / 8u, 1u);
      });

    ioGraph.AddTransferPass("Sky_SkyLightCdfUpload",
      {
        Gpu::PassResourceAccess::ReadBuffer(_SkyLightCdfBuf, Gpu::ResourceState::TransferSrc),
        Gpu::PassResourceAccess::WriteTexture(_SkyLightCdfTex, Gpu::ResourceState::TransferDst)
      },
      [this]( Gpu::CommandList & ioCmd )
      {
        ioCmd.CopyBufferToTexture(_SkyLightCdfBuf, _SkyLightCdfTex, 0u);
      });

    _LastIblWindOffset = windOffset;
    ++_Version;
  }

  // 4. Aerial Perspective Camera Volume LUT (updated per frame for active camera frustum)
  ioGraph.AddGraphicsPass("Sky_AerialPerspLut",
    {
      Gpu::PassResourceAccess::ReadTexture(_TransmittanceLutTex, Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadTexture(_MultiScatLutTex, Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::WriteTexture(_AerialPerspLutTex, Gpu::ResourceState::ColorAttachment)
    },
    [this, paramsAddr, aerialCamAddr]( Gpu::CommandList & ioCmd )
    {
      Gpu::RenderPassColorAttachment att;
      att._Texture = _AerialPerspLutTex;
      att._LoadOp  = Gpu::LoadOp::DontCare;
      att._StoreOp = Gpu::StoreOp::Store;
      ioCmd.BeginRendering(kAerialAtlasW, kAerialAtlasH, { att }, nullptr);
      ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(kAerialAtlasW), static_cast<float>(kAerialAtlasH));
      ioCmd.SetScissor(0, 0, kAerialAtlasW, kAerialAtlasH);
      ioCmd.BindPipeline(_AerialPerspPipe);
      ioCmd.BindBindlessSet(_AerialPerspPipe, 0u);
      SkyAerialPush push{ paramsAddr, aerialCamAddr };
      ioCmd.PushConstants(_AerialPerspPipe, &push, sizeof(push));
      ioCmd.Draw(3u, 1u, 0u, 0u);
      ioCmd.EndRendering();
    });

  _CachedSettings = iSettings;
  _CachedSunDir   = sunDir;
  _CachedMoonDir  = moonDir;
  _CachedAltKm    = altKm;
  _HasValidLuts   = true;
  _Active         = true;
  return true;
}

SkyAtmosphereGpuInfo SkyAtmosphere::GetGpuInfo() const
{
  SkyAtmosphereGpuInfo info;
  if ( !IsActive() )
    return info;

  info._Active              = true;
  info._ParamsBufAddr       = _LastParamsAddr;
  info._TransmittanceLutIdx = _Device->GetBindlessTextureIndex(_TransmittanceLutTex);
  info._MultiScatLutIdx     = _Device->GetBindlessTextureIndex(_MultiScatLutTex);
  info._SkyViewLutIdx       = _Device->GetBindlessTextureIndex(_SkyViewLutTex);
  info._AerialPerspLutIdx   = _Device->GetBindlessTextureIndex(_AerialPerspLutTex);
  info._SkyLightEnvTexIdx   = _Device->GetBindlessTextureIndex(_SkyLightEnvTex);
  info._SkyLightCdfTexIdx   = _Device->GetBindlessTextureIndex(_SkyLightCdfTex);
  info._ClampSamplerIdx     = _Device->GetBindlessSamplerIndex(_ClampLinearSampler);
  info._EnvSamplerIdx       = _Device->GetBindlessSamplerIndex(_EnvRepeatSampler);
  info._Version             = _Version;

  info._TransmittanceLutTex = _TransmittanceLutTex;
  info._MultiScatLutTex     = _MultiScatLutTex;
  info._SkyViewLutTex       = _SkyViewLutTex;
  info._AerialPerspLutTex   = _AerialPerspLutTex;
  info._SkyLightEnvTex      = _SkyLightEnvTex;
  info._SkyLightCdfTex      = _SkyLightCdfTex;

  info._SunShaftsEnabled    = _LastSunShaftsEnabled;
  info._SunShaftIntensity   = _LastSunShaftIntensity;
  info._SunShaftDecay       = _LastSunShaftDecay;
  info._SunShaftDensity     = _LastSunShaftDensity;
  info._DominantLightDir    = _LastDominantLightDir;
  info._DominantLightColor  = _LastDominantLightColor;
  return info;
}

} // namespace RTRT::Render
