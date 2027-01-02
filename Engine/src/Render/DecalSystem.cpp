#include <RTRT/Render/DecalSystem.h>
#include <RTRT/Render/DeferredPipeline.h>

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace RTRT::Render
{

namespace
{

struct alignas(16) DecalPushParams
{
  Mat4x4   _InvViewProj       = Mat4x4(1.0f);
  uint64_t _DecalsAddr        = 0u;
  uint32_t _Width             = 0u;
  uint32_t _Height            = 0u;
  uint32_t _DepthTexIdx       = 0u;
  uint32_t _NormalRoughTexIdx = 0u;
  uint32_t _MotionTexIdx      = 0u;
  uint32_t _PointSamplerIdx   = 0u;
  uint32_t _LinearSamplerIdx  = 0u;
  uint32_t _DecalCount        = 0u;
  uint32_t _Pad0              = 0u;
  uint32_t _Pad1              = 0u;
};
static_assert(sizeof(DecalPushParams) == 112u, "DecalPushParams must be 112 bytes");

void BuildDecalWorldMatrix( const DecalDesc & iDesc,
                            Mat4x4 & oWorld,
                            Mat4x4 & oInvWorld,
                            Vec3 & oWorldNormal )
{
  const Vec3 halfExt(
    std::max(iDesc._HalfExtents.x, 1e-3f),
    std::max(iDesc._HalfExtents.y, 1e-3f),
    std::max(iDesc._HalfExtents.z, 1e-3f));

  Mat4x4 rot(1.0f);
  if ( iDesc._UseExplicitRotation )
  {
    const glm::quat q = glm::normalize(glm::quat(
      iDesc._ExplicitRotation.w,
      iDesc._ExplicitRotation.x,
      iDesc._ExplicitRotation.y,
      iDesc._ExplicitRotation.z));
    rot = glm::mat4_cast(q);
    oWorldNormal = glm::normalize(Vec3(rot[2]));
  }
  else
  {
    const float nLen = glm::length(iDesc._Normal);
    const Vec3 N = ( nLen > 1e-5f ) ? ( iDesc._Normal / nLen ) : Vec3(0.0f, 1.0f, 0.0f);
    const Vec3 refUp = ( std::abs(N.y) < 0.98f ) ? Vec3(0.0f, 1.0f, 0.0f) : Vec3(0.0f, 0.0f, 1.0f);
    const Vec3 baseT = glm::normalize(glm::cross(refUp, N));
    const Vec3 baseB = glm::normalize(glm::cross(N, baseT));

    const float c = std::cos(iDesc._RollRadians);
    const float s = std::sin(iDesc._RollRadians);
    const Vec3 T = baseT * c + baseB * s;
    const Vec3 B = -baseT * s + baseB * c;

    rot[0] = Vec4(T, 0.0f);
    rot[1] = Vec4(B, 0.0f);
    rot[2] = Vec4(N, 0.0f);
    rot[3] = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
    oWorldNormal = N;
  }

  oWorld = glm::translate(Mat4x4(1.0f), iDesc._Center) * rot * glm::scale(Mat4x4(1.0f), halfExt);

  // Exact analytical inverse of T * R * S avoids numerical drift on thin projection depths
  const Mat4x4 invScale = glm::scale(Mat4x4(1.0f), Vec3(1.0f / halfExt.x, 1.0f / halfExt.y, 1.0f / halfExt.z));
  const Mat4x4 invRot   = glm::transpose(rot);
  const Mat4x4 invTrans = glm::translate(Mat4x4(1.0f), -iDesc._Center);
  oInvWorld = invScale * invRot * invTrans;
}

// Clip box faces in homogeneous space. Side planes matter for grazing impacts
// where the closest corners are below the screen or behind the camera.
// Leaving the far plane open keeps the exit face when the eye is inside.
bool ClipDecalFaces( const Vec4 iCorners[8], float oRect[4] )
{
  static constexpr int faces[6][4] = {
    { 0, 1, 3, 2 }, { 4, 5, 7, 6 }, { 0, 2, 6, 4 },
    { 1, 3, 7, 5 }, { 0, 1, 5, 4 }, { 2, 3, 7, 6 }
  };
  static const Vec4 planes[] = {
    { 0, 0, 1, 0 }, { 1, 0, 0, 1 }, { -1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, -1, 0, 1 }
  };

  Vec2 low(1.0f);
  Vec2 high(-1.0f);
  for ( const auto & face : faces )
  {
    // Each half-space can add at most one vertex to a convex polygon.
    Vec4 buffers[2][9];
    Vec4 * input = buffers[0];
    Vec4 * output = buffers[1];
    int count = 4;
    for ( int i = 0; i < count; ++i )
      input[i] = iCorners[face[i]];

    for ( const Vec4 & plane : planes )
    {
      int written = 0;
      Vec4 prev = input[count - 1];
      float prevDist = glm::dot(plane, prev);
      for ( int i = 0; i < count; ++i )
      {
        const Vec4 curr = input[i];
        const float dist = glm::dot(plane, curr);
        if ( ( prevDist < 0.0f && dist > 0.0f ) || ( prevDist > 0.0f && dist < 0.0f ) )
          output[written++] = glm::mix(prev, curr, prevDist / ( prevDist - dist ));
        if ( dist >= 0.0f )
          output[written++] = curr;
        prev = curr;
        prevDist = dist;
      }
      count = written;
      if ( count == 0 )
        break;
      std::swap(input, output);
    }

    for ( int i = 0; i < count; ++i )
    {
      const Vec2 ndc = Vec2(input[i]) / input[i].w;
      low = glm::min(low, ndc);
      high = glm::max(high, ndc);
    }
  }
  oRect[0] = low.x;
  oRect[1] = low.y;
  oRect[2] = high.x;
  oRect[3] = high.y;
  return high.x > low.x && high.y > low.y;
}

bool ComputeDecalNdcRect( const Mat4x4 & iViewProj,
                          const Mat4x4 & iDecalWorld,
                          bool iClipBounds, float oNdcRect[4] )
{
  const Mat4x4 mvp = iViewProj * iDecalWorld;

  // Quick Gribb-Hartmann clip-space plane rejection across the 8 OBB corners
  int outLeft = 0, outRight = 0, outTop = 0, outBottom = 0, outNear = 0, outFar = 0;
  Vec4 corners[8];
  bool anyBehindNear = false;
  float minX =  2.0f;
  float minY =  2.0f;
  float maxX = -2.0f;
  float maxY = -2.0f;

  for ( int corner = 0; corner < 8; ++corner )
  {
    const Vec4 local(
      ( corner & 1 ) ? 1.0f : -1.0f,
      ( corner & 2 ) ? 1.0f : -1.0f,
      ( corner & 4 ) ? 1.0f : -1.0f,
      1.0f);
    const Vec4 clip = mvp * local;
    if ( iClipBounds )
      corners[corner] = clip;

    if ( clip.x < -clip.w ) ++outLeft;
    if ( clip.x >  clip.w ) ++outRight;
    if ( clip.y < -clip.w ) ++outTop;
    if ( clip.y >  clip.w ) ++outBottom;
    if ( clip.z <  0.0f   ) ++outNear;
    if ( clip.z >  clip.w ) ++outFar;

    if ( clip.w <= 1e-4f )
    {
      anyBehindNear = true;
    }
    else
    {
      const float invW = 1.0f / clip.w;
      const float nx = clip.x * invW;
      const float ny = clip.y * invW;
      minX = std::min(minX, nx);
      minY = std::min(minY, ny);
      maxX = std::max(maxX, nx);
      maxY = std::max(maxY, ny);
    }
  }

  if ( ( outLeft == 8 ) || ( outRight == 8 ) || ( outTop == 8 )
    || ( outBottom == 8 ) || ( outNear == 8 ) || ( outFar == 8 ) )
  {
    return false;
  }

  if ( iClipBounds && ( outNear || outLeft || outRight || outTop || outBottom ) )
    return ClipDecalFaces(corners, oNdcRect);

  if ( anyBehindNear )
  {
    oNdcRect[0] = -1.0f;
    oNdcRect[1] = -1.0f;
    oNdcRect[2] =  1.0f;
    oNdcRect[3] =  1.0f;
    return true;
  }

  oNdcRect[0] = std::clamp(minX, -1.0f, 1.0f);
  oNdcRect[1] = std::clamp(minY, -1.0f, 1.0f);
  oNdcRect[2] = std::clamp(maxX, -1.0f, 1.0f);
  oNdcRect[3] = std::clamp(maxY, -1.0f, 1.0f);
  return ( oNdcRect[2] > oNdcRect[0] ) && ( oNdcRect[3] > oNdcRect[1] );
}

} // namespace

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------
DecalSystem::~DecalSystem()
{
  Shutdown();
}

bool DecalSystem::Initialize(
  Gpu::Device &        iDevice,
  Gpu::SlangCompiler * iCompiler,
  uint32_t             iMaxDecals,
  std::string *        oError )
{
  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "DecalSystem::Initialize failed: Gpu::Device is not initialized.";
    return false;
  }

  Shutdown();
  _Device    = &iDevice;
  _MaxDecals = std::max(1u, iMaxDecals);
  _Entries.assign(_MaxDecals, DecalEntry{});
  _StagingGpuDecals.reserve(_MaxDecals);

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
  const auto vs = compiler->CompileFile("Shaders/Slang/Deferred/Decals.slang", "VSMain", Gpu::ShaderStage::Vertex, searchPaths);
  const auto fs = compiler->CompileFile("Shaders/Slang/Deferred/Decals.slang", "FSMain", Gpu::ShaderStage::Fragment, searchPaths);
  if ( !vs._Success || !fs._Success )
  {
    if ( oError )
      *oError = "DecalSystem: Decals.slang compile failed: " + vs._Diagnostics + "\n" + fs._Diagnostics;
    Shutdown();
    return false;
  }

  Gpu::GraphicsPipelineDesc pipeDesc;
  pipeDesc._VertexShader     = vs.ToShaderBlob();
  pipeDesc._FragmentShader   = fs.ToShaderBlob();
  pipeDesc._ColorFormats     = { Gpu::Format::RGBA16Float };
  pipeDesc._CullMode         = Gpu::CullMode::None;
  pipeDesc._DepthTestEnable  = false;
  pipeDesc._DepthWriteEnable = false;
  pipeDesc._BlendMode        = Gpu::BlendMode::AlphaBlend;
  pipeDesc._ColorWriteMask   = 0x07u; // Write RGB Albedo only; preserve rtAlbedoMetal.a (Metallic)
  pipeDesc._PushConstantSize = sizeof(DecalPushParams);
  pipeDesc._UseBindlessSet   = true;
  pipeDesc._DebugName        = "Deferred_Decals";

  _Pipeline = _Device->CreateGraphicsPipeline(pipeDesc, oError);
  if ( !_Pipeline.IsValid() )
  {
    Shutdown();
    return false;
  }

  const uint64_t initialBytes = static_cast<uint64_t>(_MaxDecals) * sizeof(GpuDecalData);
  for ( uint32_t i = 0u; i < kBufferRingSize; ++i )
  {
    Gpu::BufferDesc bd;
    bd._Size        = initialBytes;
    bd._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
    bd._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
    bd._DebugName   = "Deferred_DecalsSSBO";
    _DecalBuffers[i] = _Device->CreateBuffer(bd);
    if ( !_DecalBuffers[i].IsValid() )
    {
      if ( oError )
        *oError = "DecalSystem::Initialize failed: could not allocate decal SSBO.";
      Shutdown();
      return false;
    }
    _BufferCapacities[i] = initialBytes;
  }

  _Initialized = true;
  return true;
}

void DecalSystem::Shutdown()
{
  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();
    if ( _Pipeline.IsValid() )
      _Device->DestroyPipeline(_Pipeline);
    for ( uint32_t i = 0u; i < kBufferRingSize; ++i )
    {
      if ( _DecalBuffers[i].IsValid() )
        _Device->DestroyBuffer(_DecalBuffers[i]);
      _DecalBuffers[i]     = Gpu::BufferHandle::Invalid();
      _BufferCapacities[i] = 0u;
    }
  }

  _Pipeline          = Gpu::PipelineHandle::Invalid();
  _Entries.clear();
  _StagingGpuDecals.clear();
  _RingWriteCursor   = 0u;
  _ActiveCount       = 0u;
  _LastRenderedCount = 0u;
  _SpawnCounter      = 0u;
  _RingIndex         = 0u;
  _Device            = nullptr;
  _Initialized       = false;
}

void DecalSystem::SetMaxDecals( uint32_t iMaxDecals )
{
  const uint32_t clamped = std::max(1u, iMaxDecals);
  if ( clamped == _MaxDecals && !_Entries.empty() )
    return;

  _MaxDecals = clamped;
  _Entries.assign(_MaxDecals, DecalEntry{});
  _RingWriteCursor = 0u;
  _ActiveCount     = 0u;
}

// ----------------------------------------------------------------------------
// Simulation & Ring-Buffer Management
// ----------------------------------------------------------------------------
uint32_t DecalSystem::SpawnDecal( const DecalDesc & iDesc )
{
  if ( _Entries.empty() )
    _Entries.assign(std::max(1u, _MaxDecals), DecalEntry{});

  const uint32_t slot = _RingWriteCursor % static_cast<uint32_t>(_Entries.size());
  _RingWriteCursor = ( slot + 1u ) % static_cast<uint32_t>(_Entries.size());

  DecalEntry & dst = _Entries[slot];
  if ( !dst._Alive )
    ++_ActiveCount;

  dst._Desc       = iDesc;
  dst._AgeSeconds = 0.0f;
  dst._SpawnOrder = ++_SpawnCounter;
  dst._Alive      = true;
  BuildDecalWorldMatrix(iDesc, dst._WorldMatrix, dst._InvWorldMatrix, dst._WorldNormal);
  return slot;
}

void DecalSystem::Update( float iDeltaTime )
{
  if ( iDeltaTime <= 0.0f || _ActiveCount == 0u )
    return;

  uint32_t alive = 0u;
  for ( DecalEntry & e : _Entries )
  {
    if ( !e._Alive )
      continue;

    e._AgeSeconds += iDeltaTime;
    if ( ( e._Desc._LifetimeSeconds > 0.0f ) && ( e._AgeSeconds >= e._Desc._LifetimeSeconds ) )
    {
      e._Alive = false;
      continue;
    }
    ++alive;
  }
  _ActiveCount = alive;
}

void DecalSystem::Clear()
{
  for ( DecalEntry & e : _Entries )
    e._Alive = false;
  _RingWriteCursor   = 0u;
  _ActiveCount       = 0u;
  _LastRenderedCount = 0u;
}

// ----------------------------------------------------------------------------
// RenderGraph Pass Recording
// ----------------------------------------------------------------------------
void DecalSystem::RecordPass(
  Gpu::RenderGraph &         ioGraph,
  const GpuScene &           iScene,
  const DeferredCameraData & iCamera,
  uint32_t                   iWidth,
  uint32_t                   iHeight,
  Gpu::TextureHandle         iAlbedoMetalTex,
  Gpu::TextureHandle         iNormalRoughTex,
  Gpu::TextureHandle         iMotionTex,
  Gpu::TextureHandle         iDepthTex,
  uint32_t                   iPointSamplerIdx )
{
  _LastRenderedCount = 0u;
  if ( !_Initialized || !_Device || !_Pipeline.IsValid() || ( _ActiveCount == 0u )
    || !iAlbedoMetalTex.IsValid() || !iDepthTex.IsValid() || ( iWidth == 0u ) || ( iHeight == 0u ) )
  {
    return;
  }

  // Sort alive decals oldest-to-newest so newer impacts cleanly layer on top of older marks
  std::vector<uint32_t> aliveIndices;
  aliveIndices.reserve(_ActiveCount);
  for ( uint32_t i = 0u; i < static_cast<uint32_t>(_Entries.size()); ++i )
  {
    if ( _Entries[i]._Alive )
      aliveIndices.push_back(i);
  }
  std::sort(aliveIndices.begin(), aliveIndices.end(), [&]( uint32_t iA, uint32_t iB ) {
    return _Entries[iA]._SpawnOrder < _Entries[iB]._SpawnOrder;
  });

  _StagingGpuDecals.clear();
  for ( uint32_t idx : aliveIndices )
  {
    const DecalEntry & e = _Entries[idx];
    float fade = 1.0f;
    if ( ( e._Desc._LifetimeSeconds > 0.0f ) && ( e._Desc._FadeOutSeconds > 1e-4f ) )
    {
      const float remaining = e._Desc._LifetimeSeconds - e._AgeSeconds;
      if ( remaining < e._Desc._FadeOutSeconds )
        fade = std::clamp(remaining / e._Desc._FadeOutSeconds, 0.0f, 1.0f);
    }

    const float effectiveAlpha = std::clamp(e._Desc._Opacity * fade, 0.0f, 1.0f);
    if ( effectiveAlpha <= 1e-4f )
      continue;

    GpuDecalData gd;
    if ( !ComputeDecalNdcRect(iCamera._ViewProj, e._WorldMatrix, iCamera._ClipDecalBounds, gd._NdcRect) )
      continue;

    gd._InvWorldMatrix  = e._InvWorldMatrix;
    gd._ColorTint[0]    = e._Desc._AlbedoColor.x;
    gd._ColorTint[1]    = e._Desc._AlbedoColor.y;
    gd._ColorTint[2]    = e._Desc._AlbedoColor.z;
    gd._ColorTint[3]    = effectiveAlpha;
    gd._NormalAndCos[0] = e._WorldNormal.x;
    gd._NormalAndCos[1] = e._WorldNormal.y;
    gd._NormalAndCos[2] = e._WorldNormal.z;
    gd._NormalAndCos[3] = e._Desc._MinNormalCos;
    gd._AlbedoTexIdx    = e._Desc._AlbedoTexture.IsValid()
      ? iScene.GetBindlessTextureIndex(e._Desc._AlbedoTexture)
      : Gpu::Device::kInvalidBindlessIndex;
    gd._Flags           = ( e._Desc._IgnoreReceiverMask ? 1u : 0u )
                        | ( e._Desc._ProceduralRadialMask ? 2u : 0u );
    gd._FadePower       = 1.0f;
    _StagingGpuDecals.push_back(gd);
  }

  if ( _StagingGpuDecals.empty() )
    return;

  const uint32_t ringSlot = _RingIndex;
  _RingIndex = ( _RingIndex + 1u ) % kBufferRingSize;

  const uint64_t requiredBytes = static_cast<uint64_t>(_StagingGpuDecals.size()) * sizeof(GpuDecalData);
  if ( !_DecalBuffers[ringSlot].IsValid() || ( _BufferCapacities[ringSlot] < requiredBytes ) )
  {
    if ( _DecalBuffers[ringSlot].IsValid() )
      _Device->DestroyBuffer(_DecalBuffers[ringSlot]);

    const uint64_t newCap = std::max(requiredBytes * 2u, static_cast<uint64_t>(_MaxDecals) * sizeof(GpuDecalData));
    Gpu::BufferDesc bd;
    bd._Size        = newCap;
    bd._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
    bd._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
    bd._DebugName   = "Deferred_DecalsSSBO";
    _DecalBuffers[ringSlot] = _Device->CreateBuffer(bd);
    _BufferCapacities[ringSlot] = _DecalBuffers[ringSlot].IsValid() ? newCap : 0u;
  }

  const Gpu::BufferHandle decalBuf = _DecalBuffers[ringSlot];
  if ( !decalBuf.IsValid() )
    return;

  _Device->UploadBuffer(decalBuf, _StagingGpuDecals.data(), requiredBytes);

  const uint32_t decalCount = static_cast<uint32_t>(_StagingGpuDecals.size());
  _LastRenderedCount = decalCount;

  DecalPushParams push;
  push._InvViewProj       = iCamera._InvViewProj;
  push._DecalsAddr        = _Device->GetBufferDeviceAddress(decalBuf);
  push._Width             = iWidth;
  push._Height            = iHeight;
  push._DepthTexIdx       = _Device->GetBindlessTextureIndex(iDepthTex);
  push._NormalRoughTexIdx = iNormalRoughTex.IsValid() ? _Device->GetBindlessTextureIndex(iNormalRoughTex) : 0xFFFFFFFFu;
  push._MotionTexIdx      = iMotionTex.IsValid()      ? _Device->GetBindlessTextureIndex(iMotionTex)      : 0xFFFFFFFFu;
  push._PointSamplerIdx   = iPointSamplerIdx;
  push._LinearSamplerIdx  = iScene.GetAddresses()._DefaultSamplerIdx;
  push._DecalCount        = decalCount;

  std::vector<Gpu::PassResourceAccess> accesses = {
    Gpu::PassResourceAccess::ReadTexture(iDepthTex,        Gpu::ResourceState::ShaderRead),
    Gpu::PassResourceAccess::WriteTexture(iAlbedoMetalTex, Gpu::ResourceState::ColorAttachment)
  };
  if ( iNormalRoughTex.IsValid() )
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(iNormalRoughTex, Gpu::ResourceState::ShaderRead));
  if ( iMotionTex.IsValid() )
    accesses.push_back(Gpu::PassResourceAccess::ReadTexture(iMotionTex, Gpu::ResourceState::ShaderRead));

  const Gpu::PipelineHandle pipe = _Pipeline;
  ioGraph.AddGraphicsPass(
    "Deferred_Decals",
    std::move(accesses),
    [pipe, push, decalCount, iWidth, iHeight, iAlbedoMetalTex]( Gpu::CommandList & ioCmd ) {
      Gpu::RenderPassColorAttachment c0;
      c0._Texture = iAlbedoMetalTex;
      c0._LoadOp  = Gpu::LoadOp::Load;
      c0._StoreOp = Gpu::StoreOp::Store;

      ioCmd.BeginRendering(iWidth, iHeight, { c0 });
      ioCmd.SetViewport(0.0f, 0.0f, static_cast<float>(iWidth), static_cast<float>(iHeight));
      ioCmd.SetScissor(0, 0, iWidth, iHeight);
      ioCmd.BindPipeline(pipe);
      ioCmd.BindBindlessSet(pipe, 0u);
      ioCmd.PushConstants(pipe, &push, sizeof(push));
      ioCmd.Draw(6u * decalCount);
      ioCmd.EndRendering();
    });
}

} // namespace RTRT::Render
