#include <RTRT/Render/ParticleSystem.h>
#include <RTRT/Render/DeferredPipeline.h>
#include <RTRT/Assets/Vfs.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

#include <glm/gtc/matrix_transform.hpp>

namespace RTRT::Render
{

namespace
{

constexpr float kTwoPi = 6.28318530718f;
constexpr float kDegToRad = 0.01745329252f;

struct alignas(16) ParticleFrameParamsGpu
{
  Mat4x4   _ViewProj         = Mat4x4(1.0f);
  Mat4x4   _InvViewProj      = Mat4x4(1.0f);
  float    _CameraPos[4]     = { 0.0f, 0.0f, 3.0f, 0.0f };
  float    _CameraForward[4] = { 0.0f, 0.0f, -1.0f, 0.0f };
  uint64_t _VerticesAddr     = 0u;
  uint64_t _LightsAddr       = 0u;
  uint32_t _LightCount       = 0u;
  uint32_t _Width            = 0u;
  uint32_t _Height           = 0u;
  uint32_t _DepthTexIdx      = 0xFFFFFFFFu;
  uint32_t _PointSamplerIdx  = 0u;
  uint32_t _LinearSamplerIdx = 0u;
  uint32_t _Pad0             = 0u;
  uint32_t _Pad1             = 0u;
};
static_assert(sizeof(ParticleFrameParamsGpu) == 208u, "ParticleFrameParamsGpu must be 208 bytes");

struct alignas(16) ParticleDrawPushParams
{
  uint64_t _ParamsAddr         = 0u;
  uint64_t _ParticlesAddr      = 0u;
  uint32_t _FirstParticleIndex = 0u;
  uint32_t _Pad0               = 0u;
  uint32_t _Pad1               = 0u;
  uint32_t _Pad2               = 0u;
};
static_assert(sizeof(ParticleDrawPushParams) == 32u, "ParticleDrawPushParams must be 32 bytes");

const char * RenderModeToString( ParticleRenderMode iMode )
{
  switch ( iMode )
  {
    case ParticleRenderMode::VelocityStretched: return "VelocityStretched";
    case ParticleRenderMode::Mesh3D:            return "Mesh3D";
    case ParticleRenderMode::Billboard:
    default:                                    return "Billboard";
  }
}

ParticleRenderMode RenderModeFromString( const std::string & iStr )
{
  if ( iStr == "VelocityStretched" ) return ParticleRenderMode::VelocityStretched;
  if ( iStr == "Mesh3D" )            return ParticleRenderMode::Mesh3D;
  return ParticleRenderMode::Billboard;
}

const char * BlendModeToString( ParticleBlendMode iMode )
{
  return ( iMode == ParticleBlendMode::Additive ) ? "Additive" : "PremultipliedAlpha";
}

ParticleBlendMode BlendModeFromString( const std::string & iStr )
{
  return ( iStr == "PremultipliedAlpha" ) ? ParticleBlendMode::PremultipliedAlpha : ParticleBlendMode::Additive;
}

} // namespace

// ----------------------------------------------------------------------------
// ParticlePresetDesc (.vfx.json Serialization)
// ----------------------------------------------------------------------------
std::string ParticlePresetDesc::SaveToJsonString( const ParticlePresetDesc & iPreset )
{
  nlohmann::json j;
  j["formatVersion"]         = 1;
  j["name"]                  = iPreset._Name;
  j["renderMode"]            = RenderModeToString(iPreset._RenderMode);
  j["blendMode"]             = BlendModeToString(iPreset._BlendMode);
  j["scalableBurst"]         = iPreset._ScalableBurst;
  j["emitRate"]              = iPreset._EmitRate;
  j["burstCount"]            = iPreset._BurstCount;
  j["lifetimeRange"]         = { iPreset._LifetimeRange.x, iPreset._LifetimeRange.y };
  j["speedRange"]            = { iPreset._SpeedRange.x, iPreset._SpeedRange.y };
  j["spreadConeDegrees"]     = iPreset._SpreadConeDegrees;
  j["gravity"]               = { iPreset._Gravity.x, iPreset._Gravity.y, iPreset._Gravity.z };
  j["linearDrag"]            = iPreset._LinearDrag;
  j["startSizeRange"]        = { iPreset._StartSizeRange.x, iPreset._StartSizeRange.y };
  j["endSizeScale"]          = iPreset._EndSizeScale;
  j["velocityStretchFactor"] = iPreset._VelocityStretchFactor;
  j["startColorHdr"]         = { iPreset._StartColorHdr.x, iPreset._StartColorHdr.y, iPreset._StartColorHdr.z, iPreset._StartColorHdr.w };
  j["endColorHdr"]           = { iPreset._EndColorHdr.x, iPreset._EndColorHdr.y, iPreset._EndColorHdr.z, iPreset._EndColorHdr.w };
  j["softDepthFadeDistance"] = iPreset._SoftDepthFadeDistance;
  j["spinSpeedRange"]        = { iPreset._SpinSpeedRange.x, iPreset._SpinSpeedRange.y };
  j["floorBounceEnabled"]    = iPreset._FloorBounceEnabled;
  j["floorBounceY"]          = iPreset._FloorBounceY;
  j["bounceRestitution"]     = iPreset._BounceRestitution;
  j["bounceFriction"]        = iPreset._BounceFriction;
  j["meshRoughness"]         = iPreset._MeshRoughness;
  j["atlasCols"]             = iPreset._AtlasCols;
  j["atlasRows"]             = iPreset._AtlasRows;
  j["atlasTileIndex"]        = iPreset._AtlasTileIndex;
  j["textureAssetKey"]       = iPreset._TextureAssetKey;
  j["meshAssetKey"]          = iPreset._MeshAssetKey;
  return j.dump(2);
}

bool ParticlePresetDesc::LoadFromJsonString(
  const std::string &  iJson,
  ParticlePresetDesc & oPreset,
  std::string *        oError )
{
  nlohmann::json j = nlohmann::json::parse(iJson, nullptr, false);
  if ( j.is_discarded() || !j.is_object() )
  {
    if ( oError )
      *oError = "ParticlePresetDesc::LoadFromJsonString failed: invalid JSON document.";
    return false;
  }

  auto readVec2 = [&]( const char * iKey, Vec2 iDef ) -> Vec2 {
    if ( j.contains(iKey) && j[iKey].is_array() && ( j[iKey].size() >= 2u ) )
      return Vec2(j[iKey][0].get<float>(), j[iKey][1].get<float>());
    return iDef;
  };
  auto readVec3 = [&]( const char * iKey, Vec3 iDef ) -> Vec3 {
    if ( j.contains(iKey) && j[iKey].is_array() && ( j[iKey].size() >= 3u ) )
      return Vec3(j[iKey][0].get<float>(), j[iKey][1].get<float>(), j[iKey][2].get<float>());
    return iDef;
  };
  auto readVec4 = [&]( const char * iKey, Vec4 iDef ) -> Vec4 {
    if ( j.contains(iKey) && j[iKey].is_array() && ( j[iKey].size() >= 4u ) )
      return Vec4(j[iKey][0].get<float>(), j[iKey][1].get<float>(), j[iKey][2].get<float>(), j[iKey][3].get<float>());
    return iDef;
  };

  ParticlePresetDesc p;
  p._Name                  = j.value("name", p._Name);
  p._RenderMode            = RenderModeFromString(j.value("renderMode", std::string("Billboard")));
  p._BlendMode             = BlendModeFromString(j.value("blendMode", std::string("Additive")));
  p._ScalableBurst         = j.value("scalableBurst", false);
  p._EmitRate              = j.value("emitRate", p._EmitRate);
  p._BurstCount            = j.value("burstCount", p._BurstCount);
  p._LifetimeRange         = readVec2("lifetimeRange", p._LifetimeRange);
  p._SpeedRange            = readVec2("speedRange", p._SpeedRange);
  p._SpreadConeDegrees     = j.value("spreadConeDegrees", p._SpreadConeDegrees);
  p._Gravity               = readVec3("gravity", p._Gravity);
  p._LinearDrag            = j.value("linearDrag", p._LinearDrag);
  p._StartSizeRange        = readVec2("startSizeRange", p._StartSizeRange);
  p._EndSizeScale          = j.value("endSizeScale", p._EndSizeScale);
  p._VelocityStretchFactor = j.value("velocityStretchFactor", p._VelocityStretchFactor);
  p._StartColorHdr         = readVec4("startColorHdr", p._StartColorHdr);
  p._EndColorHdr           = readVec4("endColorHdr", p._EndColorHdr);
  p._SoftDepthFadeDistance = j.value("softDepthFadeDistance", p._SoftDepthFadeDistance);
  p._SpinSpeedRange        = readVec2("spinSpeedRange", p._SpinSpeedRange);
  p._FloorBounceEnabled    = j.value("floorBounceEnabled", p._FloorBounceEnabled);
  p._FloorBounceY          = j.value("floorBounceY", p._FloorBounceY);
  p._BounceRestitution     = j.value("bounceRestitution", p._BounceRestitution);
  p._BounceFriction        = j.value("bounceFriction", p._BounceFriction);
  p._MeshRoughness         = j.value("meshRoughness", p._MeshRoughness);
  p._AtlasCols             = std::max(1u, j.value("atlasCols", p._AtlasCols));
  p._AtlasRows             = std::max(1u, j.value("atlasRows", p._AtlasRows));
  p._AtlasTileIndex        = j.value("atlasTileIndex", p._AtlasTileIndex);
  p._TextureAssetKey       = j.value("textureAssetKey", std::string());
  p._MeshAssetKey          = j.value("meshAssetKey", std::string());

  oPreset = std::move(p);
  return true;
}

bool ParticlePresetDesc::SaveToFile(
  const ParticlePresetDesc & iPreset,
  const std::string &        iFilePath,
  std::string *              oError )
{
  std::ofstream ofs(iFilePath, std::ios::out | std::ios::trunc);
  if ( !ofs.is_open() )
  {
    if ( oError )
      *oError = "ParticlePresetDesc::SaveToFile failed to open '" + iFilePath + "'.";
    return false;
  }
  ofs << SaveToJsonString(iPreset);
  return ofs.good();
}

bool ParticlePresetDesc::LoadFromFile(
  const std::string &  iFilePath,
  ParticlePresetDesc & oPreset,
  std::string *        oError )
{
  std::string content;
  if ( !Assets::Vfs::Get().ReadText(iFilePath, content) )
  {
    if ( oError )
      *oError = "ParticlePresetDesc::LoadFromFile failed to open '" + iFilePath + "'.";
    return false;
  }
  return LoadFromJsonString(content, oPreset, oError);
}

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------
ParticleSystem::~ParticleSystem()
{
  Shutdown();
}

bool ParticleSystem::Initialize(
  Gpu::Device &        iDevice,
  Gpu::SlangCompiler * iCompiler,
  uint32_t             iMaxParticles,
  std::string *        oError )
{
  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "ParticleSystem::Initialize failed: Gpu::Device is not initialized.";
    return false;
  }

  Shutdown();
  _Device = &iDevice;
  Reserve(std::max(64u, iMaxParticles));

  Gpu::SlangCompiler localCompiler;
  Gpu::SlangCompiler * compiler = iCompiler;
  if ( !compiler )
  {
    if ( !localCompiler.Initialize(oError) )
    {
      Shutdown();
      return false;
    }
    compiler = &localCompiler;
  }

  const std::vector<std::string> searchPaths = { "Shaders/Slang/Core", "Shaders/Slang/Deferred" };

  // 1. Soft HDR Billboard Pipelines (PremultipliedAlpha + Additive)
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/Deferred/Particles.slang", "BillboardVSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/Deferred/Particles.slang", "BillboardFSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "ParticleSystem: Particles.slang (Billboard) compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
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
    desc._BlendMode        = Gpu::BlendMode::PremultipliedAlpha;
    desc._PushConstantSize = sizeof(ParticleDrawPushParams);
    desc._UseBindlessSet   = true;
    desc._DebugName        = "Deferred_Particles_BillboardPremul";

    _BillboardPremulPipe = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_BillboardPremulPipe.IsValid() )
    {
      Shutdown();
      return false;
    }

    desc._BlendMode = Gpu::BlendMode::Additive;
    desc._DebugName = "Deferred_Particles_BillboardAdditive";
    _BillboardAdditivePipe = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_BillboardAdditivePipe.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 2. Hardware-Instanced 3D Mesh Particle Pipeline (Depth-Tested into rtHdr + rtDepth)
  {
    const auto vs = compiler->CompileFile("Shaders/Slang/Deferred/Particles.slang", "MeshVSMain", Gpu::ShaderStage::Vertex, searchPaths);
    const auto fs = compiler->CompileFile("Shaders/Slang/Deferred/Particles.slang", "MeshFSMain", Gpu::ShaderStage::Fragment, searchPaths);
    if ( !vs._Success || !fs._Success )
    {
      if ( oError )
        *oError = "ParticleSystem: Particles.slang (Mesh) compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
      Shutdown();
      return false;
    }

    Gpu::GraphicsPipelineDesc desc;
    desc._VertexShader     = vs.ToShaderBlob();
    desc._FragmentShader   = fs.ToShaderBlob();
    desc._ColorFormats     = { Gpu::Format::RGBA16Float };
    desc._DepthFormat      = Gpu::Format::D32Float;
    desc._CullMode         = Gpu::CullMode::None;
    desc._DepthTestEnable  = true;
    desc._DepthWriteEnable = true;
    desc._DepthCompareOp   = Gpu::CompareOp::LessOrEqual;
    desc._BlendMode        = Gpu::BlendMode::None;
    desc._PushConstantSize = sizeof(ParticleDrawPushParams);
    desc._UseBindlessSet   = true;
    desc._DebugName        = "Deferred_Particles_Mesh3D";

    _MeshParticlePipe = _Device->CreateGraphicsPipeline(desc, oError);
    if ( !_MeshParticlePipe.IsValid() )
    {
      Shutdown();
      return false;
    }
  }

  // 3. Ring-buffered frame params & initial particle SSBOs
  const uint64_t initBillboardBytes = static_cast<uint64_t>(std::min(_MaxParticles, 4096u)) * sizeof(GpuBillboardParticle);
  const uint64_t initMeshBytes      = static_cast<uint64_t>(std::min(_MaxParticles, 1024u)) * sizeof(GpuMeshParticle);

  for ( uint32_t i = 0u; i < kBufferRingSize; ++i )
  {
    Gpu::BufferDesc pbd;
    pbd._Size        = sizeof(ParticleFrameParamsGpu);
    pbd._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
    pbd._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
    pbd._DebugName   = "Deferred_ParticleFrameParams";
    _ParamsBuffers[i] = _Device->CreateBuffer(pbd);

    Gpu::BufferDesc bbd = pbd;
    bbd._Size           = initBillboardBytes;
    bbd._DebugName      = "Deferred_BillboardParticlesSSBO";
    _BillboardBuffers[i]  = _Device->CreateBuffer(bbd);
    _BillboardCapBytes[i] = _BillboardBuffers[i].IsValid() ? initBillboardBytes : 0u;

    Gpu::BufferDesc mbd = pbd;
    mbd._Size           = initMeshBytes;
    mbd._DebugName      = "Deferred_MeshParticlesSSBO";
    _MeshBuffers[i]  = _Device->CreateBuffer(mbd);
    _MeshCapBytes[i] = _MeshBuffers[i].IsValid() ? initMeshBytes : 0u;

    if ( !_ParamsBuffers[i].IsValid() || !_BillboardBuffers[i].IsValid() || !_MeshBuffers[i].IsValid() )
    {
      if ( oError )
        *oError = "ParticleSystem::Initialize failed: could not allocate particle ring buffers.";
      Shutdown();
      return false;
    }
  }

  _Initialized = true;
  return true;
}

void ParticleSystem::Shutdown()
{
  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();
    if ( _BillboardPremulPipe.IsValid() )   _Device->DestroyPipeline(_BillboardPremulPipe);
    if ( _BillboardAdditivePipe.IsValid() ) _Device->DestroyPipeline(_BillboardAdditivePipe);
    if ( _MeshParticlePipe.IsValid() )      _Device->DestroyPipeline(_MeshParticlePipe);

    for ( uint32_t i = 0u; i < kBufferRingSize; ++i )
    {
      if ( _ParamsBuffers[i].IsValid() )    _Device->DestroyBuffer(_ParamsBuffers[i]);
      if ( _BillboardBuffers[i].IsValid() ) _Device->DestroyBuffer(_BillboardBuffers[i]);
      if ( _MeshBuffers[i].IsValid() )      _Device->DestroyBuffer(_MeshBuffers[i]);
      _ParamsBuffers[i]     = Gpu::BufferHandle::Invalid();
      _BillboardBuffers[i]  = Gpu::BufferHandle::Invalid();
      _MeshBuffers[i]       = Gpu::BufferHandle::Invalid();
      _BillboardCapBytes[i] = 0u;
      _MeshCapBytes[i]      = 0u;
    }
  }

  _BillboardPremulPipe   = Gpu::PipelineHandle::Invalid();
  _BillboardAdditivePipe = Gpu::PipelineHandle::Invalid();
  _MeshParticlePipe      = Gpu::PipelineHandle::Invalid();
  _AliveCount            = 0u;
  _LastBillboardCount    = 0u;
  _LastMeshCount         = 0u;
  _RingIndex             = 0u;
  _Device                = nullptr;
  _Initialized           = false;
}

void ParticleSystem::Reserve( uint32_t iMaxParticles )
{
  _MaxParticles = std::clamp(iMaxParticles, 16u, 32768u);
  if ( _AliveCount > _MaxParticles )
    _AliveCount = _MaxParticles;

  _PosX.resize(_MaxParticles, 0.0f);
  _PosY.resize(_MaxParticles, 0.0f);
  _PosZ.resize(_MaxParticles, 0.0f);
  _VelX.resize(_MaxParticles, 0.0f);
  _VelY.resize(_MaxParticles, 0.0f);
  _VelZ.resize(_MaxParticles, 0.0f);
  _GravX.resize(_MaxParticles, 0.0f);
  _GravY.resize(_MaxParticles, 0.0f);
  _GravZ.resize(_MaxParticles, 0.0f);
  _Drag.resize(_MaxParticles, 0.0f);
  _Age.resize(_MaxParticles, 0.0f);
  _InvLifetime.resize(_MaxParticles, 1.0f);
  _StartSize.resize(_MaxParticles, 0.1f);
  _EndSize.resize(_MaxParticles, 0.1f);
  _Angle.resize(_MaxParticles, 0.0f);
  _SpinSpeed.resize(_MaxParticles, 0.0f);
  _AxisX.resize(_MaxParticles, 0.0f);
  _AxisY.resize(_MaxParticles, 1.0f);
  _AxisZ.resize(_MaxParticles, 0.0f);
  _StretchFactor.resize(_MaxParticles, 0.0f);
  _SoftFadeDist.resize(_MaxParticles, 0.35f);
  _FloorY.resize(_MaxParticles, 0.0f);
  _Restitution.resize(_MaxParticles, 0.45f);
  _Friction.resize(_MaxParticles, 0.75f);
  _StartR.resize(_MaxParticles, 1.0f);
  _StartG.resize(_MaxParticles, 1.0f);
  _StartB.resize(_MaxParticles, 1.0f);
  _StartA.resize(_MaxParticles, 1.0f);
  _EndR.resize(_MaxParticles, 1.0f);
  _EndG.resize(_MaxParticles, 1.0f);
  _EndB.resize(_MaxParticles, 1.0f);
  _EndA.resize(_MaxParticles, 0.0f);
  _Roughness.resize(_MaxParticles, 0.6f);
  _RenderMode.resize(_MaxParticles, 0u);
  _BlendMode.resize(_MaxParticles, 0u);
  _BurstPhase.resize(_MaxParticles, 0xFFu);
  _FloorBounce.resize(_MaxParticles, 0u);
  _AtlasPacked.resize(_MaxParticles, 0u);
  _TexHandleU64.resize(_MaxParticles, 0u);
  _MeshHandleU64.resize(_MaxParticles, 0u);
}

// ----------------------------------------------------------------------------
// Deterministic RNG & Spawning
// ----------------------------------------------------------------------------
float ParticleSystem::NextRandom01() noexcept
{
  // xorshift32 deterministic PRNG
  uint32_t x = _RngState;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  _RngState = ( x != 0u ) ? x : 0x9E3779B9u;
  return static_cast<float>(_RngState & 0x00FFFFFFu) * ( 1.0f / 16777216.0f );
}

float ParticleSystem::NextRandomRange( float iMin, float iMax ) noexcept
{
  return iMin + ( iMax - iMin ) * NextRandom01();
}

void ParticleSystem::RegisterPreset( const ParticlePresetDesc & iPreset )
{
  if ( !iPreset._Name.empty() )
    _Presets[iPreset._Name] = iPreset;
}

const ParticlePresetDesc * ParticleSystem::FindPreset( const std::string & iName ) const
{
  auto it = _Presets.find(iName);
  return ( it != _Presets.end() ) ? &it->second : nullptr;
}

uint32_t ParticleSystem::SpawnBurst(
  const ParticlePresetDesc & iPreset,
  const Vec3 &               iOrigin,
  const Vec3 &               iDirection,
  uint32_t                   iOverrideCount,
  const Assets::Registry *   iRegistry )
{
  if ( _PosX.empty() )
    Reserve(_MaxParticles);

  const uint32_t desired = ( iOverrideCount > 0u ) ? iOverrideCount : iPreset._BurstCount;
  if ( desired == 0u || _AliveCount >= _MaxParticles )
    return 0u;

  Core::TextureHandle texH = iPreset._TextureHandle;
  if ( !texH.IsValid() && iRegistry && !iPreset._TextureAssetKey.empty() )
    texH = iRegistry->FindTexture(iPreset._TextureAssetKey);

  Core::MeshHandle meshH = iPreset._MeshHandle;
  if ( !meshH.IsValid() && iRegistry && !iPreset._MeshAssetKey.empty() )
    meshH = iRegistry->FindMesh(iPreset._MeshAssetKey);

  const float dirLen = glm::length(iDirection);
  const Vec3 baseDir = ( dirLen > 1e-5f ) ? ( iDirection / dirLen ) : Vec3(0.0f, 1.0f, 0.0f);
  const Vec3 refUp   = ( std::abs(baseDir.y) < 0.98f ) ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(1.0f, 0.0f, 0.0f);
  const Vec3 tangent = glm::normalize(glm::cross(refUp, baseDir));
  const Vec3 bitan   = glm::normalize(glm::cross(baseDir, tangent));
  const float cosMax = std::cos(std::clamp(iPreset._SpreadConeDegrees, 0.0f, 180.0f) * kDegToRad);

  const uint32_t count = std::min(desired, _MaxParticles - _AliveCount);
  // Only thin complete groups of four. Small bursts and trailing sprites stay intact.
  const bool scalable = iPreset._ScalableBurst && iPreset._RenderMode == ParticleRenderMode::Billboard
    && iPreset._BlendMode == ParticleBlendMode::Additive;
  const uint32_t scalableCount = scalable ? count - count % 4u : 0u;
  for ( uint32_t i = 0u; i < count; ++i )
  {
    const uint32_t slot = _AliveCount++;

    const float u1       = NextRandom01();
    const float u2       = NextRandom01();
    const float cosTheta = 1.0f - u1 * ( 1.0f - cosMax );
    const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
    const float phi      = kTwoPi * u2;

    const Vec3 emitDir = tangent * ( std::cos(phi) * sinTheta )
                       + bitan   * ( std::sin(phi) * sinTheta )
                       + baseDir * cosTheta;

    const float speed     = std::max(0.0f, NextRandomRange(iPreset._SpeedRange.x, iPreset._SpeedRange.y));
    const float lifetime  = std::max(0.02f, NextRandomRange(iPreset._LifetimeRange.x, iPreset._LifetimeRange.y));
    const float startSize = std::max(0.002f, NextRandomRange(iPreset._StartSizeRange.x, iPreset._StartSizeRange.y));

    Vec3 spinAxis(NextRandomRange(-1.0f, 1.0f), NextRandomRange(-1.0f, 1.0f), NextRandomRange(-1.0f, 1.0f));
    const float axisLen = glm::length(spinAxis);
    spinAxis = ( axisLen > 1e-4f ) ? ( spinAxis / axisLen ) : Vec3(0.0f, 1.0f, 0.0f);

    _PosX[slot]          = iOrigin.x;
    _PosY[slot]          = iOrigin.y;
    _PosZ[slot]          = iOrigin.z;
    _VelX[slot]          = emitDir.x * speed;
    _VelY[slot]          = emitDir.y * speed;
    _VelZ[slot]          = emitDir.z * speed;
    _GravX[slot]         = iPreset._Gravity.x;
    _GravY[slot]         = iPreset._Gravity.y;
    _GravZ[slot]         = iPreset._Gravity.z;
    _Drag[slot]          = std::max(0.0f, iPreset._LinearDrag);
    _Age[slot]           = 0.0f;
    _InvLifetime[slot]   = 1.0f / lifetime;
    _StartSize[slot]     = startSize;
    _EndSize[slot]       = std::max(0.0f, startSize * iPreset._EndSizeScale);
    _Angle[slot]         = NextRandomRange(0.0f, kTwoPi);
    _SpinSpeed[slot]     = NextRandomRange(iPreset._SpinSpeedRange.x, iPreset._SpinSpeedRange.y);
    _AxisX[slot]         = spinAxis.x;
    _AxisY[slot]         = spinAxis.y;
    _AxisZ[slot]         = spinAxis.z;
    _StretchFactor[slot] = std::max(0.0f, iPreset._VelocityStretchFactor);
    _SoftFadeDist[slot]  = iPreset._SoftDepthFadeDistance;
    _FloorY[slot]        = iPreset._FloorBounceY;
    _Restitution[slot]   = std::clamp(iPreset._BounceRestitution, 0.0f, 1.0f);
    _Friction[slot]      = std::clamp(iPreset._BounceFriction, 0.0f, 1.0f);
    _StartR[slot]        = iPreset._StartColorHdr.x;
    _StartG[slot]        = iPreset._StartColorHdr.y;
    _StartB[slot]        = iPreset._StartColorHdr.z;
    _StartA[slot]        = iPreset._StartColorHdr.w;
    _EndR[slot]          = iPreset._EndColorHdr.x;
    _EndG[slot]          = iPreset._EndColorHdr.y;
    _EndB[slot]          = iPreset._EndColorHdr.z;
    _EndA[slot]          = iPreset._EndColorHdr.w;
    _Roughness[slot]     = std::clamp(iPreset._MeshRoughness, 0.05f, 1.0f);
    _RenderMode[slot]    = static_cast<uint8_t>(iPreset._RenderMode);
    _BlendMode[slot]     = static_cast<uint8_t>(iPreset._BlendMode);
    _BurstPhase[slot]    = i < scalableCount ? static_cast<uint8_t>(i % 4u) : 0xFFu;
    const uint32_t aCols = std::clamp(iPreset._AtlasCols, 1u, 255u);
    const uint32_t aRows = std::clamp(iPreset._AtlasRows, 1u, 255u);
    const uint32_t aTileEnc = ( iPreset._AtlasTileIndex >= 0 )
      ? ( std::min(static_cast<uint32_t>(iPreset._AtlasTileIndex), aCols * aRows - 1u) + 1u )
      : 0u;
    _FloorBounce[slot]   = iPreset._FloorBounceEnabled ? 1u : 0u;
    _AtlasPacked[slot]   = aCols | ( aRows << 8u ) | ( aTileEnc << 16u );
    _TexHandleU64[slot]  = texH.ToU64();
    _MeshHandleU64[slot] = meshH.ToU64();
  }

  return count;
}

uint32_t ParticleSystem::SpawnBurstByName(
  const std::string &      iPresetName,
  const Vec3 &             iOrigin,
  const Vec3 &             iDirection,
  uint32_t                 iOverrideCount,
  const Assets::Registry * iRegistry )
{
  const ParticlePresetDesc * preset = FindPreset(iPresetName);
  if ( !preset )
    return 0u;
  return SpawnBurst(*preset, iOrigin, iDirection, iOverrideCount, iRegistry);
}

void ParticleSystem::EmitFromWorld(
  World::EntityWorld &     ioWorld,
  const Assets::Registry * iRegistry,
  float                    iDeltaTime )
{
  if ( iDeltaTime <= 0.0f )
    return;

  auto * pool = ioWorld.TryGetPool<World::ParticleEmitterComponent>();
  if ( !pool )
    return;

  const auto & entities = pool->Handles();
  auto & emitters       = pool->Data();
  for ( size_t i = 0u; i < entities.size(); ++i )
  {
    World::ParticleEmitterComponent & em = emitters[i];
    if ( !em._Enabled )
      continue;

    const ParticlePresetDesc * preset = FindPreset(em._PresetName);
    if ( !preset && !em._PresetPath.empty() )
    {
      ParticlePresetDesc loaded;
      if ( ParticlePresetDesc::LoadFromFile(em._PresetPath, loaded) )
      {
        if ( em._PresetName.empty() )
          em._PresetName = loaded._Name;
        else
          loaded._Name = em._PresetName;
        RegisterPreset(loaded);
        preset = FindPreset(em._PresetName);
      }
    }
    if ( !preset )
      continue;

    Vec3 origin(0.0f);
    Vec3 upDir(0.0f, 1.0f, 0.0f);
    if ( const World::TransformComponent * tr = ioWorld.GetTransform(entities[i]) )
    {
      origin = Vec3(tr->_WorldMatrix[3]);
      const Vec3 colY = Vec3(tr->_WorldMatrix[1]);
      const float yLen = glm::length(colY);
      if ( yLen > 1e-5f )
        upDir = colY / yLen;
    }

    if ( !em._Loop )
    {
      if ( !em._BurstFired )
      {
        SpawnBurst(*preset, origin, upDir, preset->_BurstCount, iRegistry);
        em._BurstFired = true;
      }
      continue;
    }

    const float rate = std::max(0.0f, preset->_EmitRate * em._EmitRateScale);
    em._EmitAccumulator += rate * iDeltaTime;
    const uint32_t toSpawn = static_cast<uint32_t>(em._EmitAccumulator);
    if ( toSpawn > 0u )
    {
      em._EmitAccumulator -= static_cast<float>(toSpawn);
      SpawnBurst(*preset, origin, upDir, toSpawn, iRegistry);
    }
  }
}

// ----------------------------------------------------------------------------
// Contiguous SIMD-Friendly SoA Simulation Step (Zero Heap Allocations)
// ----------------------------------------------------------------------------
void ParticleSystem::Step( float iDeltaTime )
{
  if ( ( iDeltaTime <= 0.0f ) || ( _AliveCount == 0u ) )
    return;

  const uint32_t n = _AliveCount;
  float * __restrict posX  = _PosX.data();
  float * __restrict posY  = _PosY.data();
  float * __restrict posZ  = _PosZ.data();
  float * __restrict velX  = _VelX.data();
  float * __restrict velY  = _VelY.data();
  float * __restrict velZ  = _VelZ.data();
  const float * __restrict gravX = _GravX.data();
  const float * __restrict gravY = _GravY.data();
  const float * __restrict gravZ = _GravZ.data();
  const float * __restrict drag  = _Drag.data();
  float * __restrict age   = _Age.data();
  float * __restrict angle = _Angle.data();
  const float * __restrict spin  = _SpinSpeed.data();

  // Pass 1: Vectorizable velocity, drag, position, age & spin integration
  for ( uint32_t i = 0u; i < n; ++i )
  {
    const float damp = 1.0f / ( 1.0f + drag[i] * iDeltaTime );
    const float vx = ( velX[i] + gravX[i] * iDeltaTime ) * damp;
    const float vy = ( velY[i] + gravY[i] * iDeltaTime ) * damp;
    const float vz = ( velZ[i] + gravZ[i] * iDeltaTime ) * damp;

    velX[i]  = vx;
    velY[i]  = vy;
    velZ[i]  = vz;
    posX[i] += vx * iDeltaTime;
    posY[i] += vy * iDeltaTime;
    posZ[i] += vz * iDeltaTime;
    age[i]  += iDeltaTime;
    angle[i] += spin[i] * iDeltaTime;
  }

  // Pass 2: Optional floor plane bounce (debris / shell casings / sparks)
  for ( uint32_t i = 0u; i < n; ++i )
  {
    if ( ( _FloorBounce[i] != 0u ) && ( posY[i] < _FloorY[i] ) )
    {
      posY[i] = _FloorY[i];
      if ( velY[i] < 0.0f )
      {
        velY[i] = -velY[i] * _Restitution[i];
        velX[i] *= _Friction[i];
        velZ[i] *= _Friction[i];
      }
    }
  }

  // Pass 3: O(N) swap-and-pop dead particle compaction
  uint32_t i = 0u;
  while ( i < _AliveCount )
  {
    if ( _Age[i] * _InvLifetime[i] >= 1.0f )
    {
      const uint32_t last = --_AliveCount;
      if ( i != last )
      {
        _PosX[i]          = _PosX[last];
        _PosY[i]          = _PosY[last];
        _PosZ[i]          = _PosZ[last];
        _VelX[i]          = _VelX[last];
        _VelY[i]          = _VelY[last];
        _VelZ[i]          = _VelZ[last];
        _GravX[i]         = _GravX[last];
        _GravY[i]         = _GravY[last];
        _GravZ[i]         = _GravZ[last];
        _Drag[i]          = _Drag[last];
        _Age[i]           = _Age[last];
        _InvLifetime[i]   = _InvLifetime[last];
        _StartSize[i]     = _StartSize[last];
        _EndSize[i]       = _EndSize[last];
        _Angle[i]         = _Angle[last];
        _SpinSpeed[i]     = _SpinSpeed[last];
        _AxisX[i]         = _AxisX[last];
        _AxisY[i]         = _AxisY[last];
        _AxisZ[i]         = _AxisZ[last];
        _StretchFactor[i] = _StretchFactor[last];
        _SoftFadeDist[i]  = _SoftFadeDist[last];
        _FloorY[i]        = _FloorY[last];
        _Restitution[i]   = _Restitution[last];
        _Friction[i]      = _Friction[last];
        _StartR[i]        = _StartR[last];
        _StartG[i]        = _StartG[last];
        _StartB[i]        = _StartB[last];
        _StartA[i]        = _StartA[last];
        _EndR[i]          = _EndR[last];
        _EndG[i]          = _EndG[last];
        _EndB[i]          = _EndB[last];
        _EndA[i]          = _EndA[last];
        _Roughness[i]     = _Roughness[last];
        _RenderMode[i]    = _RenderMode[last];
        _BlendMode[i]     = _BlendMode[last];
        _BurstPhase[i]    = _BurstPhase[last];
        _FloorBounce[i]   = _FloorBounce[last];
        _AtlasPacked[i]   = _AtlasPacked[last];
        _TexHandleU64[i]  = _TexHandleU64[last];
        _MeshHandleU64[i] = _MeshHandleU64[last];
      }
      continue;
    }
    ++i;
  }
}

void ParticleSystem::ClearParticles()
{
  _AliveCount         = 0u;
  _LastBillboardCount = 0u;
  _LastMeshCount      = 0u;
}

// ----------------------------------------------------------------------------
// RenderGraph Pass Recording (3D Mesh Particles + Soft HDR Billboards)
// ----------------------------------------------------------------------------
void ParticleSystem::RecordPasses(
  Gpu::RenderGraph &         ioGraph,
  const GpuScene &           iScene,
  const DeferredCameraData & iCamera,
  uint32_t                   iWidth,
  uint32_t                   iHeight,
  Gpu::TextureHandle         iHdrColorTex,
  Gpu::TextureHandle         iDepthTex,
  uint32_t                   iPointSamplerIdx )
{
  _LastBillboardCount = 0u;
  _LastMeshCount      = 0u;

  if ( !_Initialized || !_Device || ( _AliveCount == 0u )
    || !iHdrColorTex.IsValid() || !iDepthTex.IsValid() || ( iWidth == 0u ) || ( iHeight == 0u ) )
  {
    return;
  }

  _StagingPremulBillboards.clear();
  _StagingAdditiveBillboards.clear();
  _StagingMeshParticles.clear();
  _StagingMeshBatches.clear();

  const Vec3 camRight = ( glm::length(iCamera._CameraRight) > 1e-5f )
    ? glm::normalize(iCamera._CameraRight) : Vec3(1.0f, 0.0f, 0.0f);
  const Vec3 camUp = ( glm::length(iCamera._CameraUp) > 1e-5f )
    ? glm::normalize(iCamera._CameraUp) : Vec3(0.0f, 1.0f, 0.0f);
  const Vec3 camFwd = ( glm::length(iCamera._CameraForward) > 1e-5f )
    ? glm::normalize(iCamera._CameraForward) : Vec3(0.0f, 0.0f, -1.0f);

  const auto & meshHeaders = iScene.GetCpuMeshHeaders();

  struct PendingMeshInstance
  {
    uint32_t        _MeshIndex = 0u;
    GpuMeshParticle _Data;
  };
  std::vector<PendingMeshInstance> pendingMeshes;
  const uint32_t stride = iCamera._AdditiveBurstStride == 4u ? 4u : ( iCamera._AdditiveBurstStride == 2u ? 2u : 1u );

  for ( uint32_t i = 0u; i < _AliveCount; ++i )
  {
    const bool thin = stride > 1u && _BurstPhase[i] != 0xFFu;
    if ( thin && _BurstPhase[i] % stride != 0u )
      continue;

    const float t    = std::clamp(_Age[i] * _InvLifetime[i], 0.0f, 1.0f);
    const float size = _StartSize[i] + ( _EndSize[i] - _StartSize[i] ) * t;
    if ( size <= 1e-4f )
      continue;

    const float cr = _StartR[i] + ( _EndR[i] - _StartR[i] ) * t;
    const float cg = _StartG[i] + ( _EndG[i] - _StartG[i] ) * t;
    const float cb = _StartB[i] + ( _EndB[i] - _StartB[i] ) * t;
    const float ca = std::clamp(_StartA[i] + ( _EndA[i] - _StartA[i] ) * t, 0.0f, 1.0f);

    const Vec3 worldPos(_PosX[i], _PosY[i], _PosZ[i]);
    // Cull particles behind the camera near plane
    if ( glm::dot(worldPos - iCamera._CameraPos, camFwd) <= 0.02f )
      continue;

    const uint32_t texIdx = ( _TexHandleU64[i] != 0u )
      ? iScene.GetBindlessTextureIndex(Core::TextureHandle::FromU64(_TexHandleU64[i]))
      : Gpu::Device::kInvalidBindlessIndex;

    const ParticleRenderMode mode = static_cast<ParticleRenderMode>(_RenderMode[i]);
    if ( mode == ParticleRenderMode::Mesh3D )
    {
      if ( _MeshHandleU64[i] == 0u )
        continue;
      const uint32_t meshIdx = iScene.GetMeshIndex(Core::MeshHandle::FromU64(_MeshHandleU64[i]));
      if ( ( meshIdx == 0xFFFFFFFFu ) || ( meshIdx >= meshHeaders.size() ) )
        continue;
      const GpuMeshHeader & mh = meshHeaders[meshIdx];
      if ( mh._IndexCount == 0u )
        continue;

      const Vec3 axis(_AxisX[i], _AxisY[i], _AxisZ[i]);
      Mat4x4 m = glm::translate(Mat4x4(1.0f), worldPos);
      m = glm::rotate(m, _Angle[i], axis);
      m = glm::scale(m, Vec3(size));

      PendingMeshInstance pmi;
      pmi._MeshIndex               = meshIdx;
      pmi._Data._WorldMatrix       = m;
      pmi._Data._ColorAndRough[0]  = cr;
      pmi._Data._ColorAndRough[1]  = cg;
      pmi._Data._ColorAndRough[2]  = cb;
      pmi._Data._ColorAndRough[3]  = _Roughness[i];
      pmi._Data._VertexOffset      = mh._VertexOffset;
      pmi._Data._TexIdx            = texIdx;
      pendingMeshes.push_back(pmi);
      continue;
    }

    if ( ca <= 1e-4f )
      continue;

    const float halfSize = 0.5f * size;
    Vec3 axisR = camRight * halfSize;
    Vec3 axisU = camUp    * halfSize;

    if ( mode == ParticleRenderMode::VelocityStretched )
    {
      const Vec3 vel(_VelX[i], _VelY[i], _VelZ[i]);
      const Vec3 velPlane = vel - camFwd * glm::dot(vel, camFwd);
      const float vpLen   = glm::length(velPlane);
      if ( vpLen > 1e-3f )
      {
        const Vec3 dirU = velPlane / vpLen;
        const Vec3 dirR = glm::normalize(glm::cross(dirU, camFwd));
        const float stretchedHalf = halfSize + glm::length(vel) * _StretchFactor[i];
        axisR = dirR * halfSize;
        axisU = dirU * stretchedHalf;
      }
    }
    else
    {
      const float c = std::cos(_Angle[i]);
      const float s = std::sin(_Angle[i]);
      axisR = ( camRight * c + camUp * s ) * halfSize;
      axisU = ( -camRight * s + camUp * c ) * halfSize;
    }

    GpuBillboardParticle bp;
    bp._PosAndSize[0] = worldPos.x;
    bp._PosAndSize[1] = worldPos.y;
    bp._PosAndSize[2] = worldPos.z;
    bp._PosAndSize[3] = halfSize;
    bp._AxisRight[0]  = axisR.x;
    bp._AxisRight[1]  = axisR.y;
    bp._AxisRight[2]  = axisR.z;
    bp._AxisRight[3]  = ( _SoftFadeDist[i] > 1e-4f ) ? ( 1.0f / _SoftFadeDist[i] ) : 0.0f;
    bp._AxisUp[0]     = axisU.x;
    bp._AxisUp[1]     = axisU.y;
    bp._AxisUp[2]     = axisU.z;
    bp._AxisUp[3]     = 0.0f;
    // Compensate additive energy in expectation without changing alpha or simulation.
    const float gain = thin ? static_cast<float>(stride) : 1.0f;
    bp._ColorHdr[0]   = cr * gain;
    bp._ColorHdr[1]   = cg * gain;
    bp._ColorHdr[2]   = cb * gain;
    bp._ColorHdr[3]   = ca;
    bp._TexIdx        = texIdx;
    {
      const uint32_t packed   = _AtlasPacked[i];
      const uint32_t cols     = std::max(1u, packed & 0xFFu);
      const uint32_t rows     = std::max(1u, ( packed >> 8u ) & 0xFFu);
      const uint32_t tileEnc  = packed >> 16u;
      const uint32_t total    = cols * rows;
      uint32_t       tileIdx  = 0u;
      if ( total > 1u )
      {
        if ( tileEnc > 0u )
          tileIdx = std::min(total - 1u, tileEnc - 1u);
        else
          tileIdx = std::min(total - 1u, static_cast<uint32_t>(t * static_cast<float>(total)));
      }
      bp._AtlasPacked = cols | ( rows << 8u ) | ( tileIdx << 16u );
    }

    if ( static_cast<ParticleBlendMode>(_BlendMode[i]) == ParticleBlendMode::Additive )
    {
      bp._Flags = 1u;
      _StagingAdditiveBillboards.push_back(bp);
    }
    else
    {
      bp._Flags = 0u;
      _StagingPremulBillboards.push_back(bp);
    }
  }

  // Group 3D mesh particles by MeshIndex so each distinct mesh draws in 1 instanced call
  if ( !pendingMeshes.empty() )
  {
    std::sort(pendingMeshes.begin(), pendingMeshes.end(), []( const PendingMeshInstance & iA, const PendingMeshInstance & iB ) {
      return iA._MeshIndex < iB._MeshIndex;
    });

    _StagingMeshParticles.reserve(pendingMeshes.size());
    for ( size_t i = 0u; i < pendingMeshes.size(); ++i )
    {
      const uint32_t mIdx = pendingMeshes[i]._MeshIndex;
      if ( _StagingMeshBatches.empty() || ( _StagingMeshBatches.back()._MeshIndex != mIdx ) )
      {
        MeshDrawBatch batch;
        batch._MeshIndex          = mIdx;
        batch._IndexOffset        = meshHeaders[mIdx]._IndexOffset;
        batch._IndexCount         = meshHeaders[mIdx]._IndexCount;
        batch._FirstParticleIndex = static_cast<uint32_t>(_StagingMeshParticles.size());
        batch._InstanceCount      = 0u;
        _StagingMeshBatches.push_back(batch);
      }
      _StagingMeshParticles.push_back(pendingMeshes[i]._Data);
      ++_StagingMeshBatches.back()._InstanceCount;
    }
  }

  // Back-to-front sort premultiplied-alpha billboards along camera forward axis
  if ( _StagingPremulBillboards.size() > 1u )
  {
    std::sort(_StagingPremulBillboards.begin(), _StagingPremulBillboards.end(),
      [&]( const GpuBillboardParticle & iA, const GpuBillboardParticle & iB ) {
        const float dA = ( iA._PosAndSize[0] - iCamera._CameraPos.x ) * camFwd.x
                       + ( iA._PosAndSize[1] - iCamera._CameraPos.y ) * camFwd.y
                       + ( iA._PosAndSize[2] - iCamera._CameraPos.z ) * camFwd.z;
        const float dB = ( iB._PosAndSize[0] - iCamera._CameraPos.x ) * camFwd.x
                       + ( iB._PosAndSize[1] - iCamera._CameraPos.y ) * camFwd.y
                       + ( iB._PosAndSize[2] - iCamera._CameraPos.z ) * camFwd.z;
        return dA > dB;
      });
  }

  const uint32_t premulCount   = static_cast<uint32_t>(_StagingPremulBillboards.size());
  const uint32_t additiveCount = static_cast<uint32_t>(_StagingAdditiveBillboards.size());
  const uint32_t totalBillboards = premulCount + additiveCount;
  const uint32_t totalMeshes     = static_cast<uint32_t>(_StagingMeshParticles.size());

  if ( ( totalBillboards == 0u ) && ( totalMeshes == 0u ) )
    return;

  const uint32_t ringSlot = _RingIndex;
  _RingIndex = ( _RingIndex + 1u ) % kBufferRingSize;

  const GpuSceneAddresses & addr = iScene.GetAddresses();

  ParticleFrameParamsGpu frameParams;
  frameParams._ViewProj         = iCamera._ViewProj;
  frameParams._InvViewProj      = iCamera._InvViewProj;
  frameParams._CameraPos[0]     = iCamera._CameraPos.x;
  frameParams._CameraPos[1]     = iCamera._CameraPos.y;
  frameParams._CameraPos[2]     = iCamera._CameraPos.z;
  frameParams._CameraForward[0] = camFwd.x;
  frameParams._CameraForward[1] = camFwd.y;
  frameParams._CameraForward[2] = camFwd.z;
  frameParams._VerticesAddr     = addr._VerticesAddr;
  frameParams._LightsAddr       = addr._LightsAddr;
  frameParams._LightCount       = addr._LightCount;
  frameParams._Width            = iWidth;
  frameParams._Height           = iHeight;
  frameParams._DepthTexIdx      = _Device->GetBindlessTextureIndex(iDepthTex);
  frameParams._PointSamplerIdx  = iPointSamplerIdx;
  frameParams._LinearSamplerIdx = addr._DefaultSamplerIdx;
  _Device->UploadBuffer(_ParamsBuffers[ringSlot], &frameParams, sizeof(frameParams));
  const uint64_t paramsAddr = _Device->GetBufferDeviceAddress(_ParamsBuffers[ringSlot]);

  auto ensureRingCapacity = [&]( Gpu::BufferHandle & ioBuf, uint64_t & ioCap, uint64_t iNeeded, const char * iName ) -> bool
  {
    if ( ioBuf.IsValid() && ( ioCap >= iNeeded ) )
      return true;
    if ( ioBuf.IsValid() )
      _Device->DestroyBuffer(ioBuf);
    const uint64_t newCap = std::max(iNeeded * 2u, uint64_t(4096u));
    Gpu::BufferDesc bd;
    bd._Size        = newCap;
    bd._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
    bd._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
    bd._DebugName   = iName;
    ioBuf = _Device->CreateBuffer(bd);
    ioCap = ioBuf.IsValid() ? newCap : 0u;
    return ioBuf.IsValid();
  };

  // Pass A: Hardware-instanced 3D Mesh Particles (writes rtHdr + rtDepth BEFORE soft billboards!)
  if ( ( totalMeshes > 0u ) && _MeshParticlePipe.IsValid() && iScene.GetIndexBuffer().IsValid() )
  {
    const uint64_t meshBytes = static_cast<uint64_t>(totalMeshes) * sizeof(GpuMeshParticle);
    if ( ensureRingCapacity(_MeshBuffers[ringSlot], _MeshCapBytes[ringSlot], meshBytes, "Deferred_MeshParticlesSSBO") )
    {
      _Device->UploadBuffer(_MeshBuffers[ringSlot], _StagingMeshParticles.data(), meshBytes);
      const uint64_t meshParticlesAddr = _Device->GetBufferDeviceAddress(_MeshBuffers[ringSlot]);
      const Gpu::PipelineHandle meshPipe = _MeshParticlePipe;
      const Gpu::BufferHandle indexBuf   = iScene.GetIndexBuffer();
      const std::vector<MeshDrawBatch> batches = _StagingMeshBatches;

      _LastMeshCount = totalMeshes;

      ioGraph.AddGraphicsPass(
        "Deferred_Particles_Meshes",
        {
          Gpu::PassResourceAccess::WriteTexture(iHdrColorTex, Gpu::ResourceState::ColorAttachment),
          Gpu::PassResourceAccess::WriteTexture(iDepthTex,    Gpu::ResourceState::DepthStencilWrite)
        },
        [meshPipe, indexBuf, paramsAddr, meshParticlesAddr, batches, iWidth, iHeight, iHdrColorTex, iDepthTex]( Gpu::CommandList & ioCmd ) {
          Gpu::RenderPassColorAttachment c0;
          c0._Texture = iHdrColorTex;
          c0._LoadOp  = Gpu::LoadOp::Load;
          c0._StoreOp = Gpu::StoreOp::Store;

          Gpu::RenderPassDepthAttachment depthAtt;
          depthAtt._Texture = iDepthTex;
          depthAtt._LoadOp  = Gpu::LoadOp::Load;
          depthAtt._StoreOp = Gpu::StoreOp::Store;

          ioCmd.BeginRendering(iWidth, iHeight, { c0 }, &depthAtt);
          ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
          ioCmd.SetScissor(0, 0, iWidth, iHeight);
          ioCmd.BindPipeline(meshPipe);
          ioCmd.BindBindlessSet(meshPipe, 0u);
          ioCmd.BindIndexBuffer(indexBuf, false, 0u);

          for ( const MeshDrawBatch & b : batches )
          {
            ParticleDrawPushParams push;
            push._ParamsAddr         = paramsAddr;
            push._ParticlesAddr      = meshParticlesAddr;
            push._FirstParticleIndex = b._FirstParticleIndex;

            ioCmd.PushConstants(meshPipe, &push, sizeof(push));
            ioCmd.DrawIndexed(b._IndexCount, b._InstanceCount, b._IndexOffset, 0, 0u);
          }

          ioCmd.EndRendering();
        });
    }
  }

  // Pass B: Soft-Depth HDR Billboards & Velocity Streaks (reads rtDepth as ShaderRead, blends into rtHdr)
  if ( totalBillboards > 0u )
  {
    _StagingAllBillboards.clear();
    _StagingAllBillboards.reserve(totalBillboards);
    _StagingAllBillboards.insert(_StagingAllBillboards.end(), _StagingPremulBillboards.begin(), _StagingPremulBillboards.end());
    _StagingAllBillboards.insert(_StagingAllBillboards.end(), _StagingAdditiveBillboards.begin(), _StagingAdditiveBillboards.end());

    const uint64_t bbBytes = static_cast<uint64_t>(totalBillboards) * sizeof(GpuBillboardParticle);
    if ( ensureRingCapacity(_BillboardBuffers[ringSlot], _BillboardCapBytes[ringSlot], bbBytes, "Deferred_BillboardParticlesSSBO") )
    {
      _Device->UploadBuffer(_BillboardBuffers[ringSlot], _StagingAllBillboards.data(), bbBytes);
      const uint64_t bbAddr = _Device->GetBufferDeviceAddress(_BillboardBuffers[ringSlot]);
      const Gpu::PipelineHandle premulPipe   = _BillboardPremulPipe;
      const Gpu::PipelineHandle additivePipe = _BillboardAdditivePipe;

      _LastBillboardCount = totalBillboards;

      ioGraph.AddGraphicsPass(
        "Deferred_Particles_Billboards",
        {
          Gpu::PassResourceAccess::ReadTexture(iDepthTex,     Gpu::ResourceState::ShaderRead),
          Gpu::PassResourceAccess::WriteTexture(iHdrColorTex, Gpu::ResourceState::ColorAttachment)
        },
        [premulPipe, additivePipe, paramsAddr, bbAddr, premulCount, additiveCount, iWidth, iHeight, iHdrColorTex]( Gpu::CommandList & ioCmd ) {
          Gpu::RenderPassColorAttachment c0;
          c0._Texture = iHdrColorTex;
          c0._LoadOp  = Gpu::LoadOp::Load;
          c0._StoreOp = Gpu::StoreOp::Store;

          ioCmd.BeginRendering(iWidth, iHeight, { c0 });
          ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
          ioCmd.SetScissor(0, 0, iWidth, iHeight);

          if ( ( premulCount > 0u ) && premulPipe.IsValid() )
          {
            ParticleDrawPushParams push;
            push._ParamsAddr         = paramsAddr;
            push._ParticlesAddr      = bbAddr;
            push._FirstParticleIndex = 0u;
            ioCmd.BindPipeline(premulPipe);
            ioCmd.BindBindlessSet(premulPipe, 0u);
            ioCmd.PushConstants(premulPipe, &push, sizeof(push));
            ioCmd.Draw(6u * premulCount);
          }

          if ( ( additiveCount > 0u ) && additivePipe.IsValid() )
          {
            ParticleDrawPushParams push;
            push._ParamsAddr         = paramsAddr;
            push._ParticlesAddr      = bbAddr;
            push._FirstParticleIndex = premulCount;
            ioCmd.BindPipeline(additivePipe);
            ioCmd.BindBindlessSet(additivePipe, 0u);
            ioCmd.PushConstants(additivePipe, &push, sizeof(push));
            ioCmd.Draw(6u * additiveCount);
          }

          ioCmd.EndRendering();
        });
    }
  }
}

} // namespace RTRT::Render
