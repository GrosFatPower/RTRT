#include "RTRT/Render/OceanSimulation.h"

#include "MathUtil.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// Push Constant Layouts (match Shaders/Slang/Ocean/*.slang)
// ----------------------------------------------------------------------------

namespace
{

struct SpectrumInitPush
{
  uint64_t _H0BufAddr        = 0u;
  int32_t  _N                = 128;
  float    _PatchSize        = 64.0f;
  float    _WindSpeed        = 12.0f;
  float    _WindDirX         = 0.819152f;
  float    _WindDirY         = 0.573576f;
  float    _Amplitude        = 0.35f;
  float    _SmallWaveDamping = 0.05f;
  int32_t  _Seed             = 1337;
};
static_assert(sizeof(SpectrumInitPush) == 40u, "SpectrumInitPush layout check");

struct SpectrumTimePush
{
  uint64_t _H0BufAddr           = 0u;
  uint64_t _SpectrumDyDxBufAddr = 0u;
  uint64_t _SpectrumDzBufAddr   = 0u;
  int32_t  _N                   = 128;
  float    _PatchSize           = 64.0f;
  float    _Time                = 0.0f;
  uint32_t _Pad0                = 0u;
};
static_assert(sizeof(SpectrumTimePush) == 40u, "SpectrumTimePush layout check");

struct OceanFftPush
{
  uint64_t _TwiddleBufAddr = 0u;
  uint64_t _InputBufAddr   = 0u;
  uint64_t _OutputBufAddr  = 0u;
  int32_t  _N              = 128;
  int32_t  _Log2N          = 7;
  int32_t  _Stage          = 0;
  int32_t  _Direction      = 0;
};
static_assert(sizeof(OceanFftPush) == 40u, "OceanFftPush layout check");

struct OceanCombinePush
{
  uint64_t _SpatialDyDxBufAddr = 0u;
  uint64_t _SpatialDzBufAddr   = 0u;
  int32_t  _N                  = 128;
  float    _PatchSize          = 64.0f;
  float    _Choppiness         = 1.1f;
  uint32_t _Pad0               = 0u;
};
static_assert(sizeof(OceanCombinePush) == 32u, "OceanCombinePush layout check");

} // namespace

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------

OceanSimulation::~OceanSimulation()
{
  Shutdown();
}

bool OceanSimulation::Initialize(
  Gpu::Device &        iDevice,
  Gpu::SlangCompiler * iCompiler,
  std::string *        oError )
{
  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "OceanSimulation::Initialize failed: Gpu::Device is not initialized.";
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

  const std::vector<std::string> searchPaths = { "Shaders/Slang/Ocean", "Shaders/Slang/Core" };

  // 1. SpectrumInit compute pipeline
  {
    const auto cs = compiler->CompileFile("Shaders/Slang/Ocean/OceanSpectrumInit.slang", "CSMain", Gpu::ShaderStage::Compute, searchPaths);
    if ( !cs._Success )
    {
      if ( oError )
        *oError = "OceanSimulation: OceanSpectrumInit.slang compile failed: " + cs._Diagnostics;
      Shutdown();
      return false;
    }
    Gpu::ComputePipelineDesc desc;
    desc._Spirv            = cs._Spirv;
    desc._EntryPoint       = "main";
    desc._PushConstantSize = sizeof(SpectrumInitPush);
    desc._UseBindlessSet   = false;
    desc._DebugName        = "Ocean_SpectrumInit";
    _SpectrumInitPipe = _Device->CreateComputePipeline(desc, oError);
    if ( !_SpectrumInitPipe.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 2. SpectrumTime compute pipeline
  {
    const auto cs = compiler->CompileFile("Shaders/Slang/Ocean/OceanSpectrumTime.slang", "CSMain", Gpu::ShaderStage::Compute, searchPaths);
    if ( !cs._Success )
    {
      if ( oError )
        *oError = "OceanSimulation: OceanSpectrumTime.slang compile failed: " + cs._Diagnostics;
      Shutdown();
      return false;
    }
    Gpu::ComputePipelineDesc desc;
    desc._Spirv            = cs._Spirv;
    desc._EntryPoint       = "main";
    desc._PushConstantSize = sizeof(SpectrumTimePush);
    desc._UseBindlessSet   = false;
    desc._DebugName        = "Ocean_SpectrumTime";
    _SpectrumTimePipe = _Device->CreateComputePipeline(desc, oError);
    if ( !_SpectrumTimePipe.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 3. 2D Radix-2 FFT compute pipeline
  {
    const auto cs = compiler->CompileFile("Shaders/Slang/Ocean/OceanFFT.slang", "CSMain", Gpu::ShaderStage::Compute, searchPaths);
    if ( !cs._Success )
    {
      if ( oError )
        *oError = "OceanSimulation: OceanFFT.slang compile failed: " + cs._Diagnostics;
      Shutdown();
      return false;
    }
    Gpu::ComputePipelineDesc desc;
    desc._Spirv            = cs._Spirv;
    desc._EntryPoint       = "main";
    desc._PushConstantSize = sizeof(OceanFftPush);
    desc._UseBindlessSet   = false;
    desc._DebugName        = "Ocean_FFT";
    _FftPipe = _Device->CreateComputePipeline(desc, oError);
    if ( !_FftPipe.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 4. Combine & Pack MRT graphics pipeline (writes RGBA16F Displacement + NormalFoam)
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/Ocean/OceanCombine.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/Ocean/OceanCombine.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "OceanSimulation: OceanCombine.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      Shutdown();
      return false;
    }
    Gpu::GraphicsPipelineDesc desc;
    desc._VertexSpirv      = vs._Spirv;
    desc._FragmentSpirv    = fs._Spirv;
    desc._ColorFormats     = { Gpu::Format::RGBA16Float, Gpu::Format::RGBA16Float };
    desc._CullMode         = Gpu::CullMode::None;
    desc._DepthTestEnable  = false;
    desc._DepthWriteEnable = false;
    desc._PushConstantSize = sizeof(OceanCombinePush);
    desc._UseBindlessSet   = false;
    desc._DebugName        = "Ocean_Combine";
    _CombinePipe = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_CombinePipe.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 5. Repeat linear sampler for seamless ocean texture tiling
  {
    Gpu::SamplerDesc sd;
    sd._MinFilter  = Gpu::FilterMode::Linear;
    sd._MagFilter  = Gpu::FilterMode::Linear;
    sd._MipFilter  = Gpu::FilterMode::Linear;
    sd._AddressU   = Gpu::AddressMode::Repeat;
    sd._AddressV   = Gpu::AddressMode::Repeat;
    sd._AddressW   = Gpu::AddressMode::Repeat;
    sd._DebugName  = "Ocean_RepeatLinear";
    _RepeatLinearSampler = _Device->CreateSampler(sd);
    if ( !_RepeatLinearSampler.IsValid() )
    {
      if ( oError )
        *oError = "OceanSimulation: Failed to create repeat linear sampler.";
      Shutdown();
      return false;
    }
  }

  _Initialized = true;
  return true;
}

void OceanSimulation::Shutdown()
{
  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();
    ReleaseFftResources();
    ReleaseGridMesh();

    if ( _RepeatLinearSampler.IsValid() ) _Device->DestroySampler(_RepeatLinearSampler);
    if ( _CombinePipe.IsValid() )         _Device->DestroyPipeline(_CombinePipe);
    if ( _FftPipe.IsValid() )             _Device->DestroyPipeline(_FftPipe);
    if ( _SpectrumTimePipe.IsValid() )    _Device->DestroyPipeline(_SpectrumTimePipe);
    if ( _SpectrumInitPipe.IsValid() )    _Device->DestroyPipeline(_SpectrumInitPipe);
  }

  _RepeatLinearSampler = {};
  _CombinePipe         = {};
  _FftPipe             = {};
  _SpectrumTimePipe    = {};
  _SpectrumInitPipe    = {};
  _Device              = nullptr;
  _Initialized         = false;
  _HasCachedSpectrum   = false;
  _HasValidOutput      = false;
}

// ----------------------------------------------------------------------------
// Resource Allocation
// ----------------------------------------------------------------------------

bool OceanSimulation::AllocateFftResources( int iResolution )
{
  if ( !_Device || !_Device->IsInitialized() )
    return false;

  const int n = OceanMath::SanitizeFftResolution(iResolution);
  if ( ( n == _FftResolution ) && _TwiddleBuf.IsValid() )
    return true;

  _Device->WaitIdle();
  ReleaseFftResources();

  int log2N = 0;
  for ( int tmp = n; tmp > 1; tmp >>= 1 )
    ++log2N;

  // Build Twiddle LUT (layout: axisIdx * log2N + stage)
  std::vector<Vec4> twiddleData;
  OceanMath::BuildTwiddleIndices(n, twiddleData);
  if ( twiddleData.size() != static_cast<size_t>(log2N) * static_cast<size_t>(n) )
    return false;

  const Gpu::BufferUsage storageBda = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
  {
    Gpu::BufferDesc bd;
    bd._Size        = static_cast<uint64_t>(twiddleData.size() * sizeof(Vec4));
    bd._Usage       = storageBda;
    bd._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
    bd._DebugName   = "Ocean_TwiddleLUT";
    _TwiddleBuf = _Device->CreateBuffer(bd, twiddleData.data());
  }

  const uint64_t gridBytes = static_cast<uint64_t>(n) * static_cast<uint64_t>(n) * sizeof(Vec4);
  auto createGridBuf = [&]( const char * iName ) -> Gpu::BufferHandle {
    Gpu::BufferDesc bd;
    bd._Size        = gridBytes;
    bd._Usage       = storageBda;
    bd._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
    bd._DebugName   = iName;
    return _Device->CreateBuffer(bd);
  };

  _FftPingBuf = createGridBuf("Ocean_FftPing");
  _FftPongBuf = createGridBuf("Ocean_FftPong");

  for ( int c = 0; c < kCascadeCount; ++c )
  {
    CascadeResources & cas = _Cascades[c];
    cas._H0Buf           = createGridBuf(c == 0 ? "Ocean_C0_H0" : "Ocean_C1_H0");
    cas._SpectrumDyDxBuf = createGridBuf(c == 0 ? "Ocean_C0_SpecDyDx" : "Ocean_C1_SpecDyDx");
    cas._SpectrumDzBuf   = createGridBuf(c == 0 ? "Ocean_C0_SpecDz" : "Ocean_C1_SpecDz");
    cas._SpatialDyDxBuf  = createGridBuf(c == 0 ? "Ocean_C0_SpatDyDx" : "Ocean_C1_SpatDyDx");
    cas._SpatialDzBuf    = createGridBuf(c == 0 ? "Ocean_C0_SpatDz" : "Ocean_C1_SpatDz");

    Gpu::TextureDesc td;
    td._Width     = static_cast<uint32_t>(n);
    td._Height    = static_cast<uint32_t>(n);
    td._Format    = Gpu::Format::RGBA16Float;
    td._Usage     = Gpu::TextureUsage::Sampled | Gpu::TextureUsage::ColorAttachment;
    td._DebugName = ( c == 0 ) ? "Ocean_C0_Disp" : "Ocean_C1_Disp";
    cas._DisplacementTex = _Device->CreateTexture(td);

    td._DebugName = ( c == 0 ) ? "Ocean_C0_NormalFoam" : "Ocean_C1_NormalFoam";
    cas._NormalFoamTex = _Device->CreateTexture(td);
  }

  _FftResolution     = n;
  _Log2N             = log2N;
  _HasCachedSpectrum = false;
  _HasValidOutput    = false;
  return _TwiddleBuf.IsValid() && _FftPingBuf.IsValid() && _FftPongBuf.IsValid();
}

void OceanSimulation::ReleaseFftResources()
{
  if ( !_Device )
    return;

  for ( int c = 0; c < kCascadeCount; ++c )
  {
    CascadeResources & cas = _Cascades[c];
    if ( cas._DisplacementTex.IsValid() ) _Device->DestroyTexture(cas._DisplacementTex);
    if ( cas._NormalFoamTex.IsValid() )   _Device->DestroyTexture(cas._NormalFoamTex);
    if ( cas._H0Buf.IsValid() )           _Device->DestroyBuffer(cas._H0Buf);
    if ( cas._SpectrumDyDxBuf.IsValid() ) _Device->DestroyBuffer(cas._SpectrumDyDxBuf);
    if ( cas._SpectrumDzBuf.IsValid() )   _Device->DestroyBuffer(cas._SpectrumDzBuf);
    if ( cas._SpatialDyDxBuf.IsValid() )  _Device->DestroyBuffer(cas._SpatialDyDxBuf);
    if ( cas._SpatialDzBuf.IsValid() )    _Device->DestroyBuffer(cas._SpatialDzBuf);
    cas = {};
  }

  if ( _FftPongBuf.IsValid() ) _Device->DestroyBuffer(_FftPongBuf);
  if ( _FftPingBuf.IsValid() ) _Device->DestroyBuffer(_FftPingBuf);
  if ( _TwiddleBuf.IsValid() ) _Device->DestroyBuffer(_TwiddleBuf);

  _FftPongBuf    = {};
  _FftPingBuf    = {};
  _TwiddleBuf    = {};
  _FftResolution = 0;
  _Log2N         = 0;
  _HasCachedSpectrum = false;
  _HasValidOutput    = false;
}

bool OceanSimulation::EnsureGridMesh( int iMeshResolution )
{
  if ( !_Device || !_Device->IsInitialized() )
    return false;

  const int res = MathUtil::Clamp(iMeshResolution, 16, 384);
  if ( _GridUvBuffer.IsValid() && _GridIndexBuffer.IsValid() && ( res == _GridResolution ) )
    return true;

  _Device->WaitIdle();
  ReleaseGridMesh();

  const int vertsPerSide = res + 1;
  std::vector<Vec2> uvs;
  uvs.reserve(static_cast<size_t>(vertsPerSide) * static_cast<size_t>(vertsPerSide));
  for ( int z = 0; z < vertsPerSide; ++z )
  {
    const float v = static_cast<float>(z) / static_cast<float>(res);
    for ( int x = 0; x < vertsPerSide; ++x )
    {
      const float u = static_cast<float>(x) / static_cast<float>(res);
      uvs.emplace_back(u, v);
    }
  }

  std::vector<uint32_t> indices;
  indices.reserve(static_cast<size_t>(res) * static_cast<size_t>(res) * 6u);
  for ( int z = 0; z < res; ++z )
  {
    for ( int x = 0; x < res; ++x )
    {
      const uint32_t i00 = static_cast<uint32_t>(z * vertsPerSide + x);
      const uint32_t i10 = static_cast<uint32_t>(z * vertsPerSide + (x + 1));
      const uint32_t i01 = static_cast<uint32_t>((z + 1) * vertsPerSide + x);
      const uint32_t i11 = static_cast<uint32_t>((z + 1) * vertsPerSide + (x + 1));

      indices.push_back(i00);
      indices.push_back(i01);
      indices.push_back(i10);

      indices.push_back(i10);
      indices.push_back(i01);
      indices.push_back(i11);
    }
  }

  {
    Gpu::BufferDesc bd;
    bd._Size        = static_cast<uint64_t>(uvs.size() * sizeof(Vec2));
    bd._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
    bd._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
    bd._DebugName   = "Ocean_GridUVs";
    _GridUvBuffer = _Device->CreateBuffer(bd, uvs.data());
  }

  {
    Gpu::BufferDesc bd;
    bd._Size        = static_cast<uint64_t>(indices.size() * sizeof(uint32_t));
    bd._Usage       = Gpu::BufferUsage::Index | Gpu::BufferUsage::TransferDst;
    bd._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
    bd._DebugName   = "Ocean_GridIndices";
    _GridIndexBuffer = _Device->CreateBuffer(bd, indices.data());
  }

  _GridResolution = res;
  _GridIndexCount = static_cast<uint32_t>(indices.size());
  return _GridUvBuffer.IsValid() && _GridIndexBuffer.IsValid();
}

void OceanSimulation::ReleaseGridMesh()
{
  if ( !_Device )
    return;

  if ( _GridIndexBuffer.IsValid() ) _Device->DestroyBuffer(_GridIndexBuffer);
  if ( _GridUvBuffer.IsValid() )    _Device->DestroyBuffer(_GridUvBuffer);
  _GridIndexBuffer = {};
  _GridUvBuffer    = {};
  _GridResolution  = 0;
  _GridIndexCount  = 0u;
}

bool OceanSimulation::NeedsSpectrumReinit( const RTRT::WaterSettings & iSettings ) const
{
  if ( !_HasCachedSpectrum )
    return true;
  if ( std::abs(iSettings._PatchSize - _CachedPatchSize) > 1e-4f )
    return true;
  if ( std::abs(iSettings._DetailPatchScale - _CachedDetailScale) > 1e-4f )
    return true;
  if ( std::abs(iSettings._WindSpeed - _CachedWindSpeed) > 1e-4f )
    return true;
  if ( std::abs(iSettings._WindDirection - _CachedWindDirection) > 1e-4f )
    return true;
  if ( std::abs(iSettings._Amplitude - _CachedAmplitude) > 1e-4f )
    return true;
  if ( std::abs(iSettings._SmallWaveDamping - _CachedSmallWaveDamp) > 1e-4f )
    return true;
  if ( iSettings._Seed != _CachedSeed )
    return true;
  return false;
}

// ----------------------------------------------------------------------------
// RecordUpdate
// ----------------------------------------------------------------------------

bool OceanSimulation::RecordUpdate(
  Gpu::RenderGraph &         ioGraph,
  const RTRT::WaterSurface & iSurface,
  bool                       iForceInit )
{
  if ( !_Initialized || !_Device )
    return false;

  const RTRT::WaterSettings & ws = iSurface._Settings;

  if ( !AllocateFftResources(ws._FftResolution) )
    return false;
  if ( !EnsureGridMesh(ws._MeshResolution) )
    return false;

  const float patch0 = std::max(ws._PatchSize, 4.0f);
  const float patch1 = std::max(patch0 * std::clamp(ws._DetailPatchScale, 0.1f, 0.8f), 2.0f);
  _Cascades[0]._PatchSize = patch0;
  _Cascades[1]._PatchSize = patch1;

  const bool reinitSpectrum = iForceInit || NeedsSpectrumReinit(ws);
  const bool timeChanged    = std::abs(iSurface._SimulationTime - _LastSimTime) > 1e-6f;
  const bool chopChanged    = std::abs(ws._Choppiness - _LastChoppiness) > 1e-5f;

  // If output textures are already valid and neither spectrum, time, nor choppiness changed,
  // inform RenderGraph that they remain in ShaderRead state and skip redundant FFT work.
  if ( _HasValidOutput && !reinitSpectrum && !timeChanged && !chopChanged )
  {
    for ( int c = 0; c < kCascadeCount; ++c )
    {
      ioGraph.ImportTexture(c == 0 ? "Ocean_C0_Disp" : "Ocean_C1_Disp", _Cascades[c]._DisplacementTex, Gpu::ResourceState::ShaderRead);
      ioGraph.ImportTexture(c == 0 ? "Ocean_C0_NormalFoam" : "Ocean_C1_NormalFoam", _Cascades[c]._NormalFoamTex, Gpu::ResourceState::ShaderRead);
    }
    return true;
  }

  const uint32_t groups = static_cast<uint32_t>((_FftResolution + 15) / 16);
  const int32_t  n      = _FftResolution;
  const int32_t  log2N  = _Log2N;

  // Pass 1: Lazy Spectrum Initialization
  if ( reinitSpectrum )
  {
    const float windRad = MathUtil::ToRadians(ws._WindDirection);
    const float windDx  = std::cos(windRad);
    const float windDy  = std::sin(windRad);

    for ( int c = 0; c < kCascadeCount; ++c )
    {
      SpectrumInitPush push;
      push._H0BufAddr        = _Device->GetBufferDeviceAddress(_Cascades[c]._H0Buf);
      push._N                = n;
      push._PatchSize        = _Cascades[c]._PatchSize;
      push._WindSpeed        = ws._WindSpeed;
      push._WindDirX         = windDx;
      push._WindDirY         = windDy;
      push._Amplitude        = ( c == 0 ) ? ws._Amplitude : ( ws._Amplitude * 0.55f );
      push._SmallWaveDamping = ( c == 0 ) ? ws._SmallWaveDamping : ( ws._SmallWaveDamping * 0.35f );
      push._Seed             = ws._Seed + c * 7919;

      const Gpu::PipelineHandle pipe = _SpectrumInitPipe;
      ioGraph.AddComputePass(
        c == 0 ? "Ocean_SpectrumInit_C0" : "Ocean_SpectrumInit_C1",
        {
          Gpu::PassResourceAccess::WriteBuffer(_Cascades[c]._H0Buf, Gpu::ResourceState::StorageReadWrite)
        },
        [pipe, push, groups]( Gpu::CommandList & ioCmd ) {
          ioCmd.BindPipeline(pipe);
          ioCmd.PushConstants(pipe, &push, sizeof(push));
          ioCmd.Dispatch(groups, groups, 1u);
        });
    }

    _HasCachedSpectrum   = true;
    _CachedPatchSize     = ws._PatchSize;
    _CachedDetailScale   = ws._DetailPatchScale;
    _CachedWindSpeed     = ws._WindSpeed;
    _CachedWindDirection = ws._WindDirection;
    _CachedAmplitude     = ws._Amplitude;
    _CachedSmallWaveDamp = ws._SmallWaveDamping;
    _CachedSeed          = ws._Seed;
  }

  // Passes 2-4: Time evolution, 2D Radix-2 IFFT, and Combine/Pack MRT for each cascade
  const uint64_t twiddleAddr = _Device->GetBufferDeviceAddress(_TwiddleBuf);
  const uint64_t pingAddr    = _Device->GetBufferDeviceAddress(_FftPingBuf);
  const uint64_t pongAddr    = _Device->GetBufferDeviceAddress(_FftPongBuf);

  for ( int c = 0; c < kCascadeCount; ++c )
  {
    const CascadeResources & cas = _Cascades[c];
    const uint64_t h0Addr        = _Device->GetBufferDeviceAddress(cas._H0Buf);
    const uint64_t specDyDxAddr  = _Device->GetBufferDeviceAddress(cas._SpectrumDyDxBuf);
    const uint64_t specDzAddr    = _Device->GetBufferDeviceAddress(cas._SpectrumDzBuf);
    const uint64_t spatDyDxAddr  = _Device->GetBufferDeviceAddress(cas._SpatialDyDxBuf);
    const uint64_t spatDzAddr    = _Device->GetBufferDeviceAddress(cas._SpatialDzBuf);

    // Pass 2: Time Evolution
    {
      SpectrumTimePush push;
      push._H0BufAddr           = h0Addr;
      push._SpectrumDyDxBufAddr = specDyDxAddr;
      push._SpectrumDzBufAddr   = specDzAddr;
      push._N                   = n;
      push._PatchSize           = cas._PatchSize;
      push._Time                = iSurface._SimulationTime;

      const Gpu::PipelineHandle pipe = _SpectrumTimePipe;
      ioGraph.AddComputePass(
        c == 0 ? "Ocean_SpectrumTime_C0" : "Ocean_SpectrumTime_C1",
        {
          Gpu::PassResourceAccess::ReadBuffer(cas._H0Buf, Gpu::ResourceState::StorageReadWrite),
          Gpu::PassResourceAccess::WriteBuffer(cas._SpectrumDyDxBuf, Gpu::ResourceState::StorageReadWrite),
          Gpu::PassResourceAccess::WriteBuffer(cas._SpectrumDzBuf, Gpu::ResourceState::StorageReadWrite)
        },
        [pipe, push, groups]( Gpu::CommandList & ioCmd ) {
          ioCmd.BindPipeline(pipe);
          ioCmd.PushConstants(pipe, &push, sizeof(push));
          ioCmd.Dispatch(groups, groups, 1u);
        });
    }

    // Pass 3: 2D Radix-2 Butterfly IFFT (for both DyDx and Dz channels)
    {
      const Gpu::PipelineHandle fftPipe   = _FftPipe;
      const Gpu::BufferHandle   pingBuf   = _FftPingBuf;
      const Gpu::BufferHandle   pongBuf   = _FftPongBuf;
      const Gpu::BufferHandle   spatDyDx  = cas._SpatialDyDxBuf;
      const Gpu::BufferHandle   spatDz    = cas._SpatialDzBuf;

      ioGraph.AddComputePass(
        c == 0 ? "Ocean_IFFT2D_C0" : "Ocean_IFFT2D_C1",
        {
          Gpu::PassResourceAccess::ReadBuffer(cas._SpectrumDyDxBuf, Gpu::ResourceState::StorageReadWrite),
          Gpu::PassResourceAccess::ReadBuffer(cas._SpectrumDzBuf, Gpu::ResourceState::StorageReadWrite),
          Gpu::PassResourceAccess::WriteBuffer(pingBuf, Gpu::ResourceState::StorageReadWrite),
          Gpu::PassResourceAccess::WriteBuffer(pongBuf, Gpu::ResourceState::StorageReadWrite),
          Gpu::PassResourceAccess::WriteBuffer(spatDyDx, Gpu::ResourceState::StorageReadWrite),
          Gpu::PassResourceAccess::WriteBuffer(spatDz, Gpu::ResourceState::StorageReadWrite)
        },
        [fftPipe, twiddleAddr, pingAddr, pongAddr, specDyDxAddr, specDzAddr, spatDyDxAddr, spatDzAddr,
         pingBuf, pongBuf, spatDyDx, spatDz, n, log2N, groups]( Gpu::CommandList & ioCmd ) {
          auto runIfft2D = [&]( uint64_t iSrcAddr, uint64_t iDstAddr, Gpu::BufferHandle iDstBuf ) {
            ioCmd.BindPipeline(fftPipe);
            uint64_t curInAddr  = iSrcAddr;
            uint64_t curOutAddr = pingAddr;
            Gpu::BufferHandle curOutBuf = pingBuf;

            // Horizontal stages
            for ( int stage = 0; stage < log2N; ++stage )
            {
              OceanFftPush push;
              push._TwiddleBufAddr = twiddleAddr;
              push._InputBufAddr   = curInAddr;
              push._OutputBufAddr  = curOutAddr;
              push._N              = n;
              push._Log2N          = log2N;
              push._Stage          = stage;
              push._Direction      = 0;

              ioCmd.PushConstants(fftPipe, &push, sizeof(push));
              ioCmd.Dispatch(groups, groups, 1u);
              ioCmd.Barrier(curOutBuf, Gpu::ResourceState::StorageReadWrite, Gpu::ResourceState::StorageReadWrite);

              curInAddr = curOutAddr;
              if ( curOutAddr == pingAddr )
              {
                curOutAddr = pongAddr;
                curOutBuf  = pongBuf;
              }
              else
              {
                curOutAddr = pingAddr;
                curOutBuf  = pingBuf;
              }
            }

            // Vertical stages (last stage writes directly into iDstAddr)
            for ( int stage = 0; stage < log2N; ++stage )
            {
              const bool isLast = ( stage == (log2N - 1) );
              const uint64_t dstAddr = isLast ? iDstAddr : curOutAddr;
              const Gpu::BufferHandle dstBuf = isLast ? iDstBuf : curOutBuf;

              OceanFftPush push;
              push._TwiddleBufAddr = twiddleAddr;
              push._InputBufAddr   = curInAddr;
              push._OutputBufAddr  = dstAddr;
              push._N              = n;
              push._Log2N          = log2N;
              push._Stage          = stage;
              push._Direction      = 1;

              ioCmd.PushConstants(fftPipe, &push, sizeof(push));
              ioCmd.Dispatch(groups, groups, 1u);
              ioCmd.Barrier(dstBuf, Gpu::ResourceState::StorageReadWrite, Gpu::ResourceState::StorageReadWrite);

              curInAddr = dstAddr;
              if ( !isLast )
              {
                if ( curOutAddr == pingAddr )
                {
                  curOutAddr = pongAddr;
                  curOutBuf  = pongBuf;
                }
                else
                {
                  curOutAddr = pingAddr;
                  curOutBuf  = pingBuf;
                }
              }
            }
          };

          runIfft2D(specDyDxAddr, spatDyDxAddr, spatDyDx);
          runIfft2D(specDzAddr,   spatDzAddr,   spatDz);
        });
    }

    // Pass 4: Combine & Pack into RGBA16F Displacement + NormalFoam sampled textures
    {
      OceanCombinePush push;
      push._SpatialDyDxBufAddr = spatDyDxAddr;
      push._SpatialDzBufAddr   = spatDzAddr;
      push._N                  = n;
      push._PatchSize          = cas._PatchSize;
      push._Choppiness         = ws._Choppiness;

      const Gpu::PipelineHandle pipe      = _CombinePipe;
      const Gpu::TextureHandle  dispTex   = cas._DisplacementTex;
      const Gpu::TextureHandle  nfTex     = cas._NormalFoamTex;
      const uint32_t            texSize   = static_cast<uint32_t>(n);

      ioGraph.AddGraphicsPass(
        c == 0 ? "Ocean_Combine_C0" : "Ocean_Combine_C1",
        {
          Gpu::PassResourceAccess::ReadBuffer(cas._SpatialDyDxBuf, Gpu::ResourceState::ShaderRead),
          Gpu::PassResourceAccess::ReadBuffer(cas._SpatialDzBuf,   Gpu::ResourceState::ShaderRead),
          Gpu::PassResourceAccess::WriteTexture(dispTex, Gpu::ResourceState::ColorAttachment),
          Gpu::PassResourceAccess::WriteTexture(nfTex,   Gpu::ResourceState::ColorAttachment)
        },
        [pipe, push, dispTex, nfTex, texSize]( Gpu::CommandList & ioCmd ) {
          Gpu::RenderPassColorAttachment c0;
          c0._Texture = dispTex;
          c0._LoadOp  = Gpu::LoadOp::DontCare;

          Gpu::RenderPassColorAttachment c1;
          c1._Texture = nfTex;
          c1._LoadOp  = Gpu::LoadOp::DontCare;

          ioCmd.BeginRendering(texSize, texSize, { c0, c1 });
          ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(texSize), static_cast<float>(texSize));
          ioCmd.SetScissor(0, 0, texSize, texSize);
          ioCmd.BindPipeline(pipe);
          ioCmd.PushConstants(pipe, &push, sizeof(push));
          ioCmd.Draw(3u);
          ioCmd.EndRendering();
        });
    }
  }

  _LastSimTime    = iSurface._SimulationTime;
  _LastChoppiness = ws._Choppiness;
  _HasValidOutput = true;
  return true;
}

// ----------------------------------------------------------------------------
// GetGpuInfo
// ----------------------------------------------------------------------------

OceanSurfaceGpuInfo OceanSimulation::GetGpuInfo() const
{
  OceanSurfaceGpuInfo info;
  if ( !_Initialized || !_Device || !_HasValidOutput )
    return info;

  info._Valid            = true;
  info._RepeatSamplerIdx = _Device->GetBindlessSamplerIndex(_RepeatLinearSampler);
  for ( int c = 0; c < kCascadeCount; ++c )
  {
    info._DispTex[c]          = _Cascades[c]._DisplacementTex;
    info._NormalFoamTex[c]    = _Cascades[c]._NormalFoamTex;
    info._DispTexIdx[c]       = _Device->GetBindlessTextureIndex(_Cascades[c]._DisplacementTex);
    info._NormalFoamTexIdx[c] = _Device->GetBindlessTextureIndex(_Cascades[c]._NormalFoamTex);
    info._PatchSize[c]        = _Cascades[c]._PatchSize;
  }

  info._GridUvBufAddr   = _GridUvBuffer.IsValid() ? _Device->GetBufferDeviceAddress(_GridUvBuffer) : 0u;
  info._GridIndexBuffer = _GridIndexBuffer;
  info._GridIndexCount  = _GridIndexCount;
  return info;
}

} // namespace RTRT::Render
