#include "RTRT/Render/GpuScene.h"

#include "Mesh.h"
#include "Renderer.h"
#include "Scene.h"
#include "Texture.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// Internal Helpers
// ----------------------------------------------------------------------------

namespace
{

struct SkinningPushParams
{
  uint64_t _VerticesAddr     = 0u;
  uint64_t _SkinVerticesAddr = 0u;
  uint64_t _BoneMatricesAddr = 0u;
  uint32_t _SrcVertexOffset  = 0u;
  uint32_t _SkinVertexOffset = 0u;
  uint32_t _DstVertexOffset  = 0u;
  uint32_t _VertexCount      = 0u;
  uint32_t _BoneMatrixOffset = 0u;
  uint32_t _BoneCount        = 0u;
  float    _InversePoseSeconds = 0.0f;
  uint32_t _Compact = 0u;
  uint64_t _PackedAddr = 0u;
};
static_assert(sizeof(SkinningPushParams) == 64u, "SkinningPushParams layout check");

std::vector<uint8_t> ConvertToRgba8( const Assets::Texture & iTex )
{
  const size_t pixelCount = static_cast<size_t>(iTex._Width) * static_cast<size_t>(iTex._Height);
  std::vector<uint8_t> rgba(pixelCount * 4u, 255u);

  if ( iTex._IsFloat )
  {
    for ( size_t i = 0; i < pixelCount; ++i )
    {
      const size_t srcBase = i * static_cast<size_t>(iTex._Channels);
      for ( int c = 0; c < std::min(iTex._Channels, 4); ++c )
      {
        const float v = std::clamp(iTex._PixelsF32[srcBase + static_cast<size_t>(c)], 0.0f, 1.0f);
        rgba[i * 4u + static_cast<size_t>(c)] = static_cast<uint8_t>(v * 255.0f + 0.5f);
      }
      if ( iTex._Channels == 1 )
      {
        rgba[i * 4u + 1u] = rgba[i * 4u + 0u];
        rgba[i * 4u + 2u] = rgba[i * 4u + 0u];
      }
    }
  }
  else
  {
    for ( size_t i = 0; i < pixelCount; ++i )
    {
      const size_t srcBase = i * static_cast<size_t>(iTex._Channels);
      for ( int c = 0; c < std::min(iTex._Channels, 4); ++c )
        rgba[i * 4u + static_cast<size_t>(c)] = iTex._PixelsU8[srcBase + static_cast<size_t>(c)];
      if ( iTex._Channels == 1 )
      {
        rgba[i * 4u + 1u] = rgba[i * 4u + 0u];
        rgba[i * 4u + 2u] = rgba[i * 4u + 0u];
      }
    }
  }

  return rgba;
}

uint64_t HashMeshPositions( const std::vector<Vec3> & iVertices )
{
  uint64_t h = 14695981039346656037ULL;
  const size_t n = iVertices.size();
  h ^= static_cast<uint64_t>(n);
  h *= 1099511628211ULL;
  if ( n == 0u )
    return h;

  const size_t step = std::max<size_t>(1u, n / 64u);
  for ( size_t i = 0u; i < n; i += step )
  {
    uint32_t bits[3] = {};
    std::memcpy(bits, &iVertices[i].x, sizeof(bits));
    for ( int c = 0; c < 3; ++c )
    {
      h ^= static_cast<uint64_t>(bits[c]);
      h *= 1099511628211ULL;
    }
  }
  // Always include the last vertex too
  {
    uint32_t bits[3] = {};
    std::memcpy(bits, &iVertices[n - 1u].x, sizeof(bits));
    for ( int c = 0; c < 3; ++c )
    {
      h ^= static_cast<uint64_t>(bits[c]);
      h *= 1099511628211ULL;
    }
  }
  return h;
}

uint16_t FloatToHalfNonNegative( float iVal )
{
  if ( !std::isfinite(iVal) || ( iVal <= 0.0f ) )
    return 0u;
  if ( iVal >= 65504.0f )
    return 0x7BFFu;

  uint32_t bits = 0u;
  std::memcpy(&bits, &iVal, sizeof(bits));
  const int32_t exp  = static_cast<int32_t>((bits >> 23u) & 0xFFu) - 127;
  const uint32_t man = bits & 0x007FFFFFu;

  if ( exp < -14 )
  {
    const int32_t shift = -14 - exp;
    if ( shift > 10 )
      return 0u;
    const uint32_t sub = (0x00800000u | man) >> static_cast<uint32_t>(13 + shift);
    return static_cast<uint16_t>(sub);
  }

  const uint32_t hExp = static_cast<uint32_t>(exp + 15) << 10u;
  const uint32_t hMan = (man + 0x00001000u) >> 13u; // round-to-nearest
  return static_cast<uint16_t>(hExp + hMan);
}

bool IsTransparentOrTransmissive( const GpuMaterialData & iMat )
{
  return ( iMat._AlphaMode == 1u ) || ( iMat._Opacity < 0.995f ) || ( iMat._SpecTrans > 0.01f );
}

} // namespace

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------

GpuScene::~GpuScene()
{
  Shutdown();
}

bool GpuScene::Initialize( Gpu::Device & iDevice, Gpu::SlangCompiler * iCompiler, std::string * oError )
{
  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "GpuScene::Initialize failed: Gpu::Device is not initialized.";
    return false;
  }

  Shutdown();
  _Device = &iDevice;

  Gpu::SamplerDesc sampDesc;
  sampDesc._MinFilter = Gpu::FilterMode::Linear;
  sampDesc._MagFilter = Gpu::FilterMode::Linear;
  sampDesc._MipFilter = Gpu::FilterMode::Linear;
  sampDesc._AddressU  = Gpu::AddressMode::Repeat;
  sampDesc._AddressV  = Gpu::AddressMode::Repeat;
  sampDesc._AddressW  = Gpu::AddressMode::Repeat;
  sampDesc._MaxAnisotropy = 8.0f;
  _DefaultSampler = _Device->CreateSampler(sampDesc);

  // Compile GPU compute skinning shader if SlangCompiler is available
  Gpu::SlangCompiler localCompiler;
  Gpu::SlangCompiler * compiler = iCompiler;
  if ( !compiler && Gpu::SlangCompiler::IsAvailable() )
  {
    if ( localCompiler.Initialize() )
      compiler = &localCompiler;
  }

  if ( compiler && compiler->IsInitialized() )
  {
    const Gpu::SlangCompileResult res = compiler->CompileFile(
      "Shaders/Slang/Core/Skinning.slang",
      "CSMain",
      Gpu::ShaderStage::Compute,
      { "Shaders/Slang/Core" });

    if ( res._Success )
    {
      Gpu::ComputePipelineDesc pipeDesc;
      pipeDesc._Shader = res.ToShaderBlob();
      pipeDesc._PushConstantSize = sizeof(SkinningPushParams);
      pipeDesc._UseBindlessSet = false;
      pipeDesc._DebugName = "GpuScene_Skinning";

      std::string pipeErr;
      _SkinningPipeline = _Device->CreateComputePipeline(pipeDesc, &pipeErr);
      if ( !_SkinningPipeline.IsValid() && oError )
        *oError = "GpuScene: failed to create skinning compute pipeline: " + pipeErr;
    }
    else if ( oError )
    {
      *oError = "GpuScene: failed to compile Skinning.slang: " + res._Diagnostics;
    }
  }

  _Initialized = true;
  RefreshAddresses();
  return true;
}

void GpuScene::ClearScene()
{
  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();
    if ( _EnvMapTexture.IsValid() )    _Device->DestroyTexture(_EnvMapTexture);
    if ( _EnvMapCdfTexture.IsValid() ) _Device->DestroyTexture(_EnvMapCdfTexture);
    for ( auto & kv : _TextureMap )
    {
      if ( kv.second.IsValid() )
        _Device->DestroyTexture(kv.second);
    }
  }

  _EnvMapTexture    = Gpu::TextureHandle::Invalid();
  _EnvMapCdfTexture = Gpu::TextureHandle::Invalid();
  _CurrentEnvMap    = Core::EnvMapHandle::Invalid();
  _TextureMap.clear();

  _CpuVertices.clear();
  _CpuIndices.clear();
  _CpuSkinVertices.clear();
  _CpuMeshHeaders.clear();
  _CpuMaterials.clear();
  _CpuInstances.clear();
  _PoseHistory.clear();
  _BaseCpuLights.clear();
  _CpuLights.clear();
  _HasInjectedSunLight = false;
  _CpuBoneMatrices.clear();
  _PendingSkinJobs.clear();
  _WaterSurfaces.clear();

  _MeshToIndex.clear();
  _MaterialToIndex.clear();
  _EntityToInstanceSlot.clear();
  _EntityToSkinnedVertexOffset.clear();
  _EntityToSkinnedVertexCapacity.clear();
  _FreeSkinnedSlices.clear();
  _DirtyVertexSpans.clear();
  _RequiredVertexBufferBytes = 0u;

  _LegacyMeshSingleIndexed.clear();
  _LegacyMeshIndexCounts.clear();
  _LegacyMeshVertexCounts.clear();
  _LegacyMeshContentHashes.clear();
  _LegacyTextureCount = 0u;
  _LegacyEnvSynced    = false;

  _VerticesDirty    = false;
  _IndicesDirty     = false;
  _SkinVertsDirty   = false;
  _MeshHeadersDirty = false;
  _MaterialsDirty   = false;
  _InstancesDirty   = false;
  _LightsDirty      = false;

  RefreshAddresses();
}

void GpuScene::Shutdown()
{
  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();

    if ( _SkinningPipeline.IsValid() ) _Device->DestroyPipeline(_SkinningPipeline);
    if ( _DefaultSampler.IsValid() )   _Device->DestroySampler(_DefaultSampler);

    if ( _EnvMapTexture.IsValid() )    _Device->DestroyTexture(_EnvMapTexture);
    if ( _EnvMapCdfTexture.IsValid() ) _Device->DestroyTexture(_EnvMapCdfTexture);

    for ( auto & kv : _TextureMap )
    {
      if ( kv.second.IsValid() )
        _Device->DestroyTexture(kv.second);
    }

    if ( _VertexBuffer.IsValid() )     _Device->DestroyBuffer(_VertexBuffer);
    if ( _IndexBuffer.IsValid() )      _Device->DestroyBuffer(_IndexBuffer);
    if ( _SkinVertexBuffer.IsValid() ) _Device->DestroyBuffer(_SkinVertexBuffer);
    DestroyRingBuffer(_MeshHeaderRing);
    DestroyRingBuffer(_MaterialRing);
    DestroyRingBuffer(_InstanceRing);
    DestroyRingBuffer(_LightRing);
    DestroyRingBuffer(_BoneMatrixRing);
  }

  _SkinningPipeline = Gpu::PipelineHandle::Invalid();
  _DefaultSampler   = Gpu::SamplerHandle::Invalid();
  _EnvMapTexture    = Gpu::TextureHandle::Invalid();
  _EnvMapCdfTexture = Gpu::TextureHandle::Invalid();
  _CurrentEnvMap    = Core::EnvMapHandle::Invalid();

  _VertexBuffer     = Gpu::BufferHandle::Invalid(); _VertexCapacityBytes     = 0u;
  _IndexBuffer      = Gpu::BufferHandle::Invalid(); _IndexCapacityBytes      = 0u;
  _SkinVertexBuffer = Gpu::BufferHandle::Invalid(); _SkinVertexCapacityBytes = 0u;
  _MeshHeaderRing   = RingBuffer{};
  _MaterialRing     = RingBuffer{};
  _InstanceRing     = RingBuffer{};
  _LightRing        = RingBuffer{};
  _BoneMatrixRing   = RingBuffer{};

  _TextureMap.clear();
  _CpuVertices.clear();
  _CpuIndices.clear();
  _CpuSkinVertices.clear();
  _CpuMeshHeaders.clear();
  _CpuMaterials.clear();
  _CpuInstances.clear();
  _PoseHistory.clear();
  _BaseCpuLights.clear();
  _CpuLights.clear();
  _HasInjectedSunLight = false;
  _CpuBoneMatrices.clear();
  _PendingSkinJobs.clear();
  _WaterSurfaces.clear();

  _MeshToIndex.clear();
  _MaterialToIndex.clear();
  _EntityToInstanceSlot.clear();
  _EntityToSkinnedVertexOffset.clear();
  _EntityToSkinnedVertexCapacity.clear();
  _FreeSkinnedSlices.clear();
  _DirtyVertexSpans.clear();
  _RequiredVertexBufferBytes = 0u;

  _LegacyMeshSingleIndexed.clear();
  _LegacyMeshIndexCounts.clear();
  _LegacyMeshVertexCounts.clear();
  _LegacyMeshContentHashes.clear();
  _LegacyTextureCount = 0u;
  _LegacyEnvSynced    = false;

  _Addresses = GpuSceneAddresses{};
  _Device = nullptr;
  _Initialized = false;
}

// ----------------------------------------------------------------------------
// Incremental Synchronization from FramePacket + Assets::Registry
// ----------------------------------------------------------------------------

bool GpuScene::SyncFromFramePacket(
  const FramePacket &        iPacket,
  const Assets::Registry &   iRegistry,
  const World::EntityWorld * iWorld )
{
  if ( !_Initialized || !_Device )
    return false;

  // 1. Textures (bindless upload, zero bucketing)
  for ( Core::TextureHandle h : iPacket._RemovedTextures )
  {
    auto it = _TextureMap.find(h.ToU64());
    if ( it != _TextureMap.end() )
    {
      _Device->DestroyTexture(it->second);
      _TextureMap.erase(it);
    }
  }
  for ( Core::TextureHandle h : iPacket._DirtyTextures )
  {
    if ( const Assets::Texture * tex = iRegistry.GetTexture(h) )
      UploadTextureAsset(h, *tex);
  }

  // 2. Environment Map + CDF
  for ( Core::EnvMapHandle h : iPacket._DirtyEnvMaps )
  {
    if ( const Assets::EnvMap * env = iRegistry.GetEnvMap(h) )
      UploadEnvMapAsset(h, *env);
  }

  // 3. Meshes -> Mega-vertex / Mega-index / Skin-vertex buffers
  for ( Core::MeshHandle h : iPacket._DirtyMeshes )
  {
    if ( const Assets::Mesh * mesh = iRegistry.GetMesh(h) )
      AppendMeshAsset(h, *mesh);
  }

  // 4. Materials -> GpuMaterialData SSBO
  for ( Core::MaterialHandle h : iPacket._DirtyMaterials )
  {
    if ( const Assets::Material * mat = iRegistry.GetMaterial(h) )
      UploadOrUpdateMaterial(h, *mat);
  }

  // 5. Instances -> GpuInstanceData SSBO + per-entity GPU skinning jobs
  for ( auto & pose : _PoseHistory )
  {
    if ( iPacket._MotionDeltaSeconds <= 0.0f )
      pose = {};
    else
      pose._Seconds += iPacket._MotionDeltaSeconds;
  }
  // Motion lasts one rendered frame. Stationary entities receive no further ECS deltas.
  for ( auto & inst : _CpuInstances )
  {
    if ( inst._PrevWorldMatrix != inst._WorldMatrix )
    {
      inst._PrevWorldMatrix = inst._WorldMatrix;
      _InstancesDirty = true;
    }
  }
  for ( Core::EntityHandle removed : iPacket._RemovedInstances )
  {
    const uint64_t entityKey = removed.ToU64();
    auto it = _EntityToInstanceSlot.find(entityKey);
    if ( it != _EntityToInstanceSlot.end() )
    {
      _CpuInstances[it->second]._Visible = 0u;
      _EntityToInstanceSlot.erase(it);
      _InstancesDirty = true;
    }

    auto skinIt = _EntityToSkinnedVertexOffset.find(entityKey);
    if ( skinIt != _EntityToSkinnedVertexOffset.end() )
    {
      auto capIt = _EntityToSkinnedVertexCapacity.find(entityKey);
      const uint32_t cap = ( capIt != _EntityToSkinnedVertexCapacity.end() ) ? capIt->second : 0u;
      if ( cap > 0u )
        _FreeSkinnedSlices.push_back(FreeSkinnedSlice{ skinIt->second, cap });
      _EntityToSkinnedVertexOffset.erase(skinIt);
      if ( capIt != _EntityToSkinnedVertexCapacity.end() )
        _EntityToSkinnedVertexCapacity.erase(capIt);
    }
  }

  _PendingSkinJobs.clear();
  _CpuBoneMatrices.clear();

  for ( const InstanceDelta & delta : iPacket._UpdatedInstances )
  {
    // Ensure referenced mesh & material are uploaded even if added before first dirty drain
    if ( delta._Mesh.IsValid() && ( _MeshToIndex.find(delta._Mesh.ToU64()) == _MeshToIndex.end() ) )
    {
      if ( const Assets::Mesh * mesh = iRegistry.GetMesh(delta._Mesh) )
        AppendMeshAsset(delta._Mesh, *mesh);
    }
    if ( delta._Material.IsValid() && ( _MaterialToIndex.find(delta._Material.ToU64()) == _MaterialToIndex.end() ) )
    {
      if ( const Assets::Material * mat = iRegistry.GetMaterial(delta._Material) )
        UploadOrUpdateMaterial(delta._Material, *mat);
    }

    const uint32_t meshIdx = GetMeshIndex(delta._Mesh);
    const uint32_t matIdx  = GetMaterialIndex(delta._Material);
    if ( meshIdx == 0xFFFFFFFFu )
      continue;

    const GpuMeshHeader & header = _CpuMeshHeaders[meshIdx];

    uint32_t slot = 0u;
    auto it = _EntityToInstanceSlot.find(delta._Entity.ToU64());
    if ( it != _EntityToInstanceSlot.end() )
    {
      slot = it->second;
    }
    else
    {
      slot = static_cast<uint32_t>(_CpuInstances.size());
      _CpuInstances.emplace_back();
      _CpuInstances.back()._Visible = 0u;
      _EntityToInstanceSlot[delta._Entity.ToU64()] = slot;
    }

    uint32_t vertexOffset = header._VertexOffset;
    bool isSkinned = false;

    if ( delta._HasSkinnedPose && iWorld && ( header._SkinVertexOffset != 0xFFFFFFFFu ) && ( header._VertexCount > 0u ) )
    {
      const World::SkinInstanceComponent * skin = iWorld->GetSkinInstance(delta._Entity);
      if ( skin && !skin->_JointMatrices.empty() )
      {
        // Keep local velocity beside posed vertices. A skipped pose reuses both slices.
        if ( _PoseHistory.size() <= slot )
          _PoseHistory.resize(slot + 1u);
        PoseHistory & pose = _PoseHistory[slot];
        bool track = iPacket._MotionDeltaSeconds > 0.0f && delta._Visible && !delta._ViewModelFill;
        if ( track && iPacket._MotionRange > 0.0f )
        {
          const float range = iPacket._MotionRange + ( pose._VelocityOffset ? iPacket._MotionHysteresis : 0.0f );
          const Vec3 deltaPos = Vec3(delta._WorldMatrix[3]) - iPacket._MotionViewer;
          track = glm::dot(deltaPos, deltaPos) <= range * range;
        }
        // Four packed uint2 velocities fit one 32-byte vertex slot.
        static_assert(sizeof(GpuVertex) == 32u);
        const uint32_t velocitySlots = iPacket._CompactVelocity ? (header._VertexCount + 3u) / 4u : header._VertexCount;
        const uint32_t required = header._VertexCount + ( track ? velocitySlots : 0u );
        uint32_t skinnedOffset = 0u;
        bool hadExistingSlice  = false;
        const uint64_t entityKey = delta._Entity.ToU64();
        auto skinIt = _EntityToSkinnedVertexOffset.find(entityKey);
        auto capIt  = _EntityToSkinnedVertexCapacity.find(entityKey);
        const uint32_t existingCap = ( capIt != _EntityToSkinnedVertexCapacity.end() ) ? capIt->second : 0u;

        if ( ( skinIt != _EntityToSkinnedVertexOffset.end() ) && ( existingCap >= required ) )
        {
          skinnedOffset    = skinIt->second;
          hadExistingSlice = true;
        }
        else
        {
          if ( ( skinIt != _EntityToSkinnedVertexOffset.end() ) && ( existingCap > 0u ) )
            _FreeSkinnedSlices.push_back(FreeSkinnedSlice{ skinIt->second, existingCap });

          // Best-fit reuse from recycled skinned output slices before growing the mega-buffer
          size_t bestIdx = _FreeSkinnedSlices.size();
          uint32_t bestCap = 0xFFFFFFFFu;
          for ( size_t fi = 0u; fi < _FreeSkinnedSlices.size(); ++fi )
          {
            const uint32_t fc = _FreeSkinnedSlices[fi]._Capacity;
            if ( ( fc >= required ) && ( fc < bestCap ) )
            {
              bestCap = fc;
              bestIdx = fi;
            }
          }

          if ( bestIdx < _FreeSkinnedSlices.size() )
          {
            const FreeSkinnedSlice reused = _FreeSkinnedSlices[bestIdx];
            _FreeSkinnedSlices[bestIdx]   = _FreeSkinnedSlices.back();
            _FreeSkinnedSlices.pop_back();
            skinnedOffset = reused._Offset;
            _EntityToSkinnedVertexOffset[entityKey]   = reused._Offset;
            _EntityToSkinnedVertexCapacity[entityKey] = reused._Capacity;
          }
          else
          {
            skinnedOffset = static_cast<uint32_t>(_CpuVertices.size());
            _CpuVertices.resize(_CpuVertices.size() + required);
            _EntityToSkinnedVertexOffset[entityKey]   = skinnedOffset;
            _EntityToSkinnedVertexCapacity[entityKey] = required;
            _RequiredVertexBufferBytes = std::max<uint64_t>(
              _RequiredVertexBufferBytes,
              static_cast<uint64_t>(_CpuVertices.size()) * sizeof(GpuVertex));
          }
        }

        // A smaller LOD can fit the old slice but has a different vertex layout.
        const bool sameMesh = _CpuInstances[slot]._MeshIndex == meshIdx;
        const bool continuous = hadExistingSlice && sameMesh && _CpuInstances[slot]._Visible
                             && pose._Compact == iPacket._CompactVelocity
                             && pose._VelocityOffset == skinnedOffset + header._VertexCount;
        if ( !track )
          pose = {};
        if ( !( hadExistingSlice && sameMesh && delta._SkipGpuSkinThisFrame && ( !track || continuous ) ) )
        {
          const uint32_t boneOffset = static_cast<uint32_t>(_CpuBoneMatrices.size());
          _CpuBoneMatrices.insert(_CpuBoneMatrices.end(), skin->_JointMatrices.begin(), skin->_JointMatrices.end());

          SkinJob job;
          job._SrcVertexOffset  = header._VertexOffset;
          job._SkinVertexOffset = header._SkinVertexOffset;
          job._DstVertexOffset  = skinnedOffset;
          job._VertexCount      = header._VertexCount;
          job._BoneMatrixOffset = boneOffset;
          job._BoneCount        = static_cast<uint32_t>(skin->_JointMatrices.size());
          if ( track )
          {
            // Negative initializes a fresh slice without reading recycled vertices.
            job._InversePoseSeconds = continuous && pose._Seconds > 0.0f && pose._Seconds < 0.25f
                                    ? 1.0f / pose._Seconds : -1.0f;
            job._Compact = iPacket._CompactVelocity;
            pose._Compact = job._Compact;
            pose._Seconds = 0.0f;
            pose._VelocityOffset = skinnedOffset + header._VertexCount;
          }
          _PendingSkinJobs.push_back(job);
        }

        vertexOffset = skinnedOffset;
        isSkinned = true;
      }
    }

    const uint32_t resolvedMatIdx = ( matIdx != 0xFFFFFFFFu ) ? matIdx : 0u;
    const bool isTransparent = ( resolvedMatIdx < _CpuMaterials.size() )
      && IsTransparentOrTransmissive(_CpuMaterials[resolvedMatIdx]);

    GpuInstanceData & inst = _CpuInstances[slot];
    if ( !inst._Visible || ( inst._MeshIndex != meshIdx ) )
      inst._PrevWorldMatrix = delta._WorldMatrix;
    inst._WorldMatrix     = delta._WorldMatrix;
    inst._MeshIndex       = meshIdx;
    inst._MaterialIndex   = resolvedMatIdx;
    inst._VertexOffset    = vertexOffset;
    inst._IndexOffset     = header._IndexOffset;
    inst._IndexCount      = header._IndexCount;
    inst._Visible         = delta._Visible ? 1u : 0u;
    inst._RayTraceMask    = ( isTransparent && ( delta._RayTraceMask == 0xFFu ) ) ? 0x02u : delta._RayTraceMask;
    inst._Flags           = ( delta._CastShadow ? 1u : 0u )
                          | ( isSkinned ? 2u : 0u )
                          | ( isTransparent ? 4u : 0u )
                          | ( delta._ReceivesDecals ? 16u : 0u )
                          | ( delta._ViewModelFill ? 32u : 0u );
    _InstancesDirty = true;
  }

  // 6. Lights -> GpuLightData SSBO
  if ( iPacket._LightsDirty )
  {
    _BaseCpuLights.clear();
    _BaseCpuLights.reserve(iPacket._Lights.size());
    for ( const LightSnapshot & l : iPacket._Lights )
    {
      GpuLightData gl;
      gl._Position[0] = l._Position.x;
      gl._Position[1] = l._Position.y;
      gl._Position[2] = l._Position.z;
      gl._Type        = static_cast<uint32_t>(l._Type);

      gl._Emission[0] = l._Emission.x;
      gl._Emission[1] = l._Emission.y;
      gl._Emission[2] = l._Emission.z;
      gl._Intensity   = l._Intensity;

      gl._DirU[0]     = l._DirU.x;
      gl._DirU[1]     = l._DirU.y;
      gl._DirU[2]     = l._DirU.z;
      gl._Radius      = l._Radius;

      gl._DirV[0]     = l._DirV.x;
      gl._DirV[1]     = l._DirV.y;
      gl._DirV[2]     = l._DirV.z;
      gl._Area        = l._Area;

      _BaseCpuLights.push_back(gl);
    }
    RebuildEffectiveLights();
  }

  FlushGpuBuffers();
  RefreshAddresses();
  return true;
}

// ----------------------------------------------------------------------------
// Incremental Synchronization from Legacy RTRT::Scene + DirtyState
// ----------------------------------------------------------------------------

bool GpuScene::SyncFromLegacyScene(
  RTRT::Scene & iScene,
  unsigned long iDirtyStates,
  bool &        oOutNeedFullAccelBuild,
  bool &        oOutNeedTlasUpdate )
{
  oOutNeedFullAccelBuild = false;
  oOutNeedTlasUpdate     = false;

  if ( !_Initialized || !_Device )
    return false;

  const auto & srcTextures  = iScene.GetTextures();
  const auto & srcMeshes    = iScene.GetMeshes();
  const auto & srcMaterials = iScene.GetMaterials();
  const auto & srcInstances = iScene.GetMeshInstances();
  const int    srcLightCnt  = iScene.GetNbLights();

  const bool dirtyTextures  = ( iDirtyStates & static_cast<unsigned long>(DirtyState::Textures) ) != 0ul;
  const bool dirtyEnvMap    = ( iDirtyStates & static_cast<unsigned long>(DirtyState::SceneEnvMap) ) != 0ul;
  const bool dirtyMeshData  = ( iDirtyStates & static_cast<unsigned long>(DirtyState::SceneMeshData) ) != 0ul;
  const bool dirtyMaterials = ( iDirtyStates & static_cast<unsigned long>(DirtyState::SceneMaterials) ) != 0ul;
  const bool dirtyInstances = ( iDirtyStates & static_cast<unsigned long>(DirtyState::SceneInstances) ) != 0ul;
  const bool dirtyLights    = ( iDirtyStates & static_cast<unsigned long>(DirtyState::SceneLights) ) != 0ul;

  // 1. Textures (native resolution bindless upload)
  if ( dirtyTextures || ( _LegacyTextureCount != srcTextures.size() ) )
  {
    const size_t startIdx = dirtyTextures ? 0u : _LegacyTextureCount;
    for ( size_t t = startIdx; t < srcTextures.size(); ++t )
    {
      const RTRT::Texture * srcTex = srcTextures[t];
      if ( !srcTex || ( srcTex->GetWidth() <= 0 ) || ( srcTex->GetHeight() <= 0 ) )
        continue;

      Assets::Texture tex;
      tex._Name     = !srcTex->Filename().empty() ? srcTex->Filename() : ( "LegacyTex_" + std::to_string(t) );
      tex._Width    = srcTex->GetWidth();
      tex._Height   = srcTex->GetHeight();
      tex._Channels = std::max(1, srcTex->GetNbComponents());

      const size_t elemCount = static_cast<size_t>(tex._Width)
        * static_cast<size_t>(tex._Height)
        * static_cast<size_t>(tex._Channels);
      if ( const unsigned char * uc = srcTex->GetUCData() )
      {
        tex._IsFloat = false;
        tex._PixelsU8.assign(uc, uc + elemCount);
      }
      else if ( const float * fp = srcTex->GetFData() )
      {
        tex._IsFloat = true;
        tex._PixelsF32.assign(fp, fp + elemCount);
      }
      else
      {
        continue;
      }

      const Core::TextureHandle handle(static_cast<uint32_t>(t + 1u), 1u);
      UploadTextureAsset(handle, tex);
    }
    _LegacyTextureCount = srcTextures.size();
  }

  // 2. HDR Environment Map
  if ( dirtyEnvMap || !_LegacyEnvSynced )
  {
    const RTRT::EnvMap & srcEnv = iScene.GetEnvMap();
    if ( srcEnv.IsInitialized() && ( srcEnv.GetWidth() > 0 ) && ( srcEnv.GetHeight() > 0 ) && srcEnv.GetRawData() )
    {
      Assets::EnvMap env;
      env._Name        = !srcEnv.Filename().empty() ? srcEnv.Filename() : "LegacyEnvMap";
      env._Width       = srcEnv.GetWidth();
      env._Height      = srcEnv.GetHeight();
      env._TotalWeight = srcEnv.GetTotalWeight();
      const size_t pxCount = static_cast<size_t>(env._Width) * static_cast<size_t>(env._Height);
      env._RawRGB.assign(srcEnv.GetRawData(), srcEnv.GetRawData() + pxCount * 3u);
      if ( srcEnv.GetCDF() )
        env._CDF.assign(srcEnv.GetCDF(), srcEnv.GetCDF() + pxCount);

      UploadEnvMapAsset(Core::EnvMapHandle(1u, 1u), env);
    }
    else
    {
      if ( _EnvMapTexture.IsValid() )    _Device->DestroyTexture(_EnvMapTexture);
      if ( _EnvMapCdfTexture.IsValid() ) _Device->DestroyTexture(_EnvMapCdfTexture);
      _EnvMapTexture    = Gpu::TextureHandle::Invalid();
      _EnvMapCdfTexture = Gpu::TextureHandle::Invalid();
    }
    _LegacyEnvSynced = true;
  }

  // 3. Meshes (full pack on topology change; fast in-place vertex slice update on deformation/animation)
  bool needFullMeshPack = ( _CpuMeshHeaders.size() != srcMeshes.size() )
    || ( _LegacyMeshIndexCounts.size() != srcMeshes.size() )
    || ( _LegacyMeshVertexCounts.size() != srcMeshes.size() );

  if ( !needFullMeshPack && dirtyMeshData )
  {
    for ( size_t m = 0u; m < srcMeshes.size(); ++m )
    {
      const RTRT::Mesh * sm = srcMeshes[m];
      const uint32_t idxCnt = sm ? static_cast<uint32_t>(sm->GetIndices().size()) : 0u;
      const uint32_t vtxCnt = sm ? static_cast<uint32_t>(sm->GetVertices().size()) : 0u;
      if ( ( idxCnt != _LegacyMeshIndexCounts[m] ) || ( vtxCnt != _LegacyMeshVertexCounts[m] ) )
      {
        needFullMeshPack = true;
        break;
      }
    }
  }

  bool meshSlicesRebuilt = false;
  if ( needFullMeshPack )
  {
    _CpuVertices.clear();
    _CpuIndices.clear();
    _CpuSkinVertices.clear();
    _CpuMeshHeaders.clear();
    _MeshToIndex.clear();
    _LegacyMeshSingleIndexed.assign(srcMeshes.size(), 0u);
    _LegacyMeshIndexCounts.assign(srcMeshes.size(), 0u);
    _LegacyMeshVertexCounts.assign(srcMeshes.size(), 0u);
    _LegacyMeshContentHashes.assign(srcMeshes.size(), 0u);

    for ( size_t m = 0u; m < srcMeshes.size(); ++m )
    {
      RTRT::Mesh * sm = srcMeshes[m];
      if ( !sm || sm->GetVertices().empty() || sm->GetIndices().empty() )
      {
        GpuMeshHeader emptyHdr = {};
        _CpuMeshHeaders.push_back(emptyHdr);
        continue;
      }

      const auto & verts   = sm->GetVertices();
      const auto & norms   = sm->GetNormals();
      const auto & uvs     = sm->GetUVs();
      const auto & indices = sm->GetIndices();

      _LegacyMeshIndexCounts[m]   = static_cast<uint32_t>(indices.size());
      _LegacyMeshVertexCounts[m]  = static_cast<uint32_t>(verts.size());
      _LegacyMeshContentHashes[m] = HashMeshPositions(verts);

      bool singleIndexed = ( norms.empty() || ( norms.size() == verts.size() ) )
        && ( uvs.empty() || ( uvs.size() == verts.size() ) );
      if ( singleIndexed )
      {
        for ( const Vec3i & idx : indices )
        {
          if ( ( idx.y >= 0 && idx.y != idx.x ) || ( idx.z >= 0 && idx.z != idx.x ) )
          {
            singleIndexed = false;
            break;
          }
        }
      }
      _LegacyMeshSingleIndexed[m] = singleIndexed ? 1u : 0u;

      const uint32_t vertexOffset = static_cast<uint32_t>(_CpuVertices.size());
      const uint32_t indexOffset  = static_cast<uint32_t>(_CpuIndices.size());
      uint32_t vertexCount = 0u;

      if ( singleIndexed )
      {
        vertexCount = static_cast<uint32_t>(verts.size());
        _CpuVertices.reserve(_CpuVertices.size() + vertexCount);
        for ( uint32_t i = 0u; i < vertexCount; ++i )
        {
          GpuVertex v;
          v._PosX = verts[i].x; v._PosY = verts[i].y; v._PosZ = verts[i].z;
          if ( i < norms.size() ) { v._NormX = norms[i].x; v._NormY = norms[i].y; v._NormZ = norms[i].z; }
          if ( i < uvs.size() )   { v._U = uvs[i].x;       v._V = uvs[i].y; }
          _CpuVertices.push_back(v);
        }
        _CpuIndices.reserve(_CpuIndices.size() + indices.size());
        for ( const Vec3i & idx : indices )
          _CpuIndices.push_back(static_cast<uint32_t>(std::max(0, idx.x)));
      }
      else
      {
        vertexCount = static_cast<uint32_t>(indices.size());
        _CpuVertices.reserve(_CpuVertices.size() + vertexCount);
        _CpuIndices.reserve(_CpuIndices.size() + vertexCount);
        for ( uint32_t i = 0u; i < vertexCount; ++i )
        {
          const Vec3i & idx = indices[i];
          GpuVertex v;
          if ( ( idx.x >= 0 ) && ( static_cast<size_t>(idx.x) < verts.size() ) )
          {
            const Vec3 & p = verts[static_cast<size_t>(idx.x)];
            v._PosX = p.x; v._PosY = p.y; v._PosZ = p.z;
          }
          if ( ( idx.y >= 0 ) && ( static_cast<size_t>(idx.y) < norms.size() ) )
          {
            const Vec3 & n = norms[static_cast<size_t>(idx.y)];
            v._NormX = n.x; v._NormY = n.y; v._NormZ = n.z;
          }
          if ( ( idx.z >= 0 ) && ( static_cast<size_t>(idx.z) < uvs.size() ) )
          {
            const Vec2 & uv = uvs[static_cast<size_t>(idx.z)];
            v._U = uv.x; v._V = uv.y;
          }
          _CpuVertices.push_back(v);
          _CpuIndices.push_back(i);
        }
      }

      const AABB<Vec3> & bb = sm->GetBoundingBox();
      GpuMeshHeader hdr;
      hdr._VertexOffset = vertexOffset;
      hdr._VertexCount  = vertexCount;
      hdr._IndexOffset  = indexOffset;
      hdr._IndexCount   = static_cast<uint32_t>(indices.size());
      hdr._BoundsMin[0] = bb._Low.x;  hdr._BoundsMin[1] = bb._Low.y;  hdr._BoundsMin[2] = bb._Low.z;
      hdr._BoundsMax[0] = bb._High.x; hdr._BoundsMax[1] = bb._High.y; hdr._BoundsMax[2] = bb._High.z;
      _CpuMeshHeaders.push_back(hdr);
    }

    _VerticesDirty         = true;
    _IndicesDirty          = true;
    _MeshHeadersDirty      = true;
    meshSlicesRebuilt      = true;
    oOutNeedFullAccelBuild = true;
  }
  else if ( dirtyMeshData )
  {
    bool anyNonSkinnedUpdated = false;
    bool hasAnyDynamicFlag    = false;
    for ( const RTRT::Mesh * sm : srcMeshes )
    {
      if ( sm && sm->IsDynamic() )
      {
        hasAnyDynamicFlag = true;
        break;
      }
    }

    for ( size_t m = 0u; m < srcMeshes.size(); ++m )
    {
      const RTRT::Mesh * sm = srcMeshes[m];
      if ( !sm || sm->GetVertices().empty() || sm->GetIndices().empty() )
        continue;
      if ( hasAnyDynamicFlag && !sm->IsDynamic() )
        continue;

      const auto & verts   = sm->GetVertices();
      const uint64_t curHash = HashMeshPositions(verts);
      if ( ( m < _LegacyMeshContentHashes.size() ) && ( curHash == _LegacyMeshContentHashes[m] ) )
        continue;
      if ( m < _LegacyMeshContentHashes.size() )
        _LegacyMeshContentHashes[m] = curHash;

      GpuMeshHeader & hdr  = _CpuMeshHeaders[m];
      const auto & norms   = sm->GetNormals();
      const auto & uvs     = sm->GetUVs();
      const auto & indices = sm->GetIndices();

      if ( _LegacyMeshSingleIndexed[m] != 0u )
      {
        for ( uint32_t i = 0u; i < hdr._VertexCount; ++i )
        {
          GpuVertex & dst = _CpuVertices[hdr._VertexOffset + i];
          dst._PosX = verts[i].x; dst._PosY = verts[i].y; dst._PosZ = verts[i].z;
          if ( i < norms.size() ) { dst._NormX = norms[i].x; dst._NormY = norms[i].y; dst._NormZ = norms[i].z; }
          if ( i < uvs.size() )   { dst._U = uvs[i].x;       dst._V = uvs[i].y; }
        }
      }
      else
      {
        for ( uint32_t i = 0u; i < hdr._VertexCount; ++i )
        {
          const Vec3i & idx = indices[i];
          GpuVertex & dst = _CpuVertices[hdr._VertexOffset + i];
          if ( ( idx.x >= 0 ) && ( static_cast<size_t>(idx.x) < verts.size() ) )
          {
            const Vec3 & p = verts[static_cast<size_t>(idx.x)];
            dst._PosX = p.x; dst._PosY = p.y; dst._PosZ = p.z;
          }
          if ( ( idx.y >= 0 ) && ( static_cast<size_t>(idx.y) < norms.size() ) )
          {
            const Vec3 & n = norms[static_cast<size_t>(idx.y)];
            dst._NormX = n.x; dst._NormY = n.y; dst._NormZ = n.z;
          }
        }
      }

      const AABB<Vec3> & bb = sm->GetBoundingBox();
      hdr._BoundsMin[0] = bb._Low.x;  hdr._BoundsMin[1] = bb._Low.y;  hdr._BoundsMin[2] = bb._Low.z;
      hdr._BoundsMax[0] = bb._High.x; hdr._BoundsMax[1] = bb._High.y; hdr._BoundsMax[2] = bb._High.z;

      // Partial upload of ONLY this changed mesh's vertex slice instead of the whole scene mega-buffer
      if ( _VertexBuffer.IsValid() && ( hdr._VertexCount > 0u ) )
      {
        const size_t sliceBytes  = static_cast<size_t>(hdr._VertexCount) * sizeof(GpuVertex);
        const size_t offsetBytes = static_cast<size_t>(hdr._VertexOffset) * sizeof(GpuVertex);
        if ( offsetBytes + sliceBytes <= _VertexCapacityBytes )
          _Device->UploadBuffer(_VertexBuffer, &_CpuVertices[hdr._VertexOffset], sliceBytes, offsetBytes);
        else
          _VerticesDirty = true;
      }
      else
      {
        _VerticesDirty = true;
      }

      _MeshHeadersDirty = true;
      if ( !sm->IsSkinned() )
        anyNonSkinnedUpdated = true;
    }

    if ( anyNonSkinnedUpdated )
      oOutNeedFullAccelBuild = true;
  }

  // 4. Materials
  if ( dirtyMaterials || dirtyTextures || ( _CpuMaterials.size() != srcMaterials.size() ) )
  {
    auto resolveLegacyTex = [&]( float iTexId ) -> uint32_t
    {
      const int idx = static_cast<int>(iTexId);
      if ( ( idx < 0 ) || ( static_cast<size_t>(idx) >= srcTextures.size() ) )
        return Gpu::Device::kInvalidBindlessIndex;
      return GetBindlessTextureIndex(Core::TextureHandle(static_cast<uint32_t>(idx + 1), 1u));
    };

    _CpuMaterials.resize(srcMaterials.size());
    for ( size_t i = 0u; i < srcMaterials.size(); ++i )
    {
      const RTRT::Material & sm = srcMaterials[i];
      GpuMaterialData gm;
      gm._Albedo[0]        = sm._Albedo.x;
      gm._Albedo[1]        = sm._Albedo.y;
      gm._Albedo[2]        = sm._Albedo.z;
      gm._Metallic         = sm._Metallic;
      gm._Emission[0]      = sm._Emission.x;
      gm._Emission[1]      = sm._Emission.y;
      gm._Emission[2]      = sm._Emission.z;
      gm._Roughness        = sm._Roughness;
      gm._MediumColor[0]   = sm._MediumColor.x;
      gm._MediumColor[1]   = sm._MediumColor.y;
      gm._MediumColor[2]   = sm._MediumColor.z;
      gm._MediumDensity    = sm._MediumDensity;
      gm._Anisotropic      = sm._Anisotropic;
      gm._Subsurface       = sm._Subsurface;
      gm._SpecTint         = sm._SpecTint;
      gm._Sheen            = sm._Sheen;
      gm._SheenTint        = sm._SheenTint;
      gm._Clearcoat        = sm._Clearcoat;
      gm._ClearcoatGloss   = sm._ClearcoatGloss;
      gm._SpecTrans        = sm._SpecTrans;
      gm._IOR              = sm._IOR;
      gm._Opacity          = sm._Opacity;
      gm._AlphaCutoff      = sm._AlphaCutoff;
      gm._Reflectance      = sm._Reflectance;
      gm._BaseColorTexIdx  = resolveLegacyTex(sm._BaseColorTexId);
      gm._MetalRoughTexIdx = resolveLegacyTex(sm._MetallicRoughnessTexID);
      gm._NormalTexIdx     = resolveLegacyTex(sm._NormalMapTexID);
      gm._EmissionTexIdx   = resolveLegacyTex(sm._EmissionMapTexID);
      gm._AlphaMode        = static_cast<uint32_t>(MaterialAlphaMode(sm));
      gm._MediumType       = static_cast<uint32_t>(std::max(0, static_cast<int>(sm._MediumType + 0.5f)));
      gm._MediumAnisotropy = sm._MediumAnisotropy;
      gm._Flags            = 0u;
      _CpuMaterials[i]     = gm;
    }
    _MaterialsDirty = true;
  }

  // 5. MeshInstances
  if ( dirtyInstances || meshSlicesRebuilt || ( _CpuInstances.size() != srcInstances.size() ) )
  {
    const size_t prevCount = _CpuInstances.size();
    std::vector<Mat4x4> prevMatrices(srcInstances.size(), Mat4x4(1.0f));
    for ( size_t i = 0u; i < srcInstances.size(); ++i )
      prevMatrices[i] = ( i < prevCount ) ? _CpuInstances[i]._WorldMatrix : srcInstances[i]._Transform;

    _CpuInstances.resize(srcInstances.size());
    for ( size_t i = 0u; i < srcInstances.size(); ++i )
    {
      const RTRT::MeshInstance & si = srcInstances[i];
      const uint32_t meshIdx = ( si._MeshID >= 0 && static_cast<size_t>(si._MeshID) < _CpuMeshHeaders.size() )
        ? static_cast<uint32_t>(si._MeshID)
        : 0xFFFFFFFFu;
      const uint32_t matIdx = ( si._MaterialID >= 0 && static_cast<size_t>(si._MaterialID) < _CpuMaterials.size() )
        ? static_cast<uint32_t>(si._MaterialID)
        : 0u;

      const bool isTransparent = ( matIdx < _CpuMaterials.size() )
        && IsTransparentOrTransmissive(_CpuMaterials[matIdx]);

      const bool isLegacySkinned = ( meshIdx != 0xFFFFFFFFu )
        && ( meshIdx < srcMeshes.size() )
        && ( srcMeshes[meshIdx] != nullptr )
        && srcMeshes[meshIdx]->IsSkinned();

      GpuInstanceData gi;
      gi._WorldMatrix     = si._Transform;
      gi._PrevWorldMatrix = prevMatrices[i];
      gi._MaterialIndex   = matIdx;
      gi._RayTraceMask    = isTransparent ? 0x02u : 0xFFu;
      gi._Flags           = 1u | ( isTransparent ? 4u : 0u ) | ( !isLegacySkinned ? 16u : 0u );

      if ( meshIdx != 0xFFFFFFFFu )
      {
        const GpuMeshHeader & hdr = _CpuMeshHeaders[meshIdx];
        gi._MeshIndex    = meshIdx;
        gi._VertexOffset = hdr._VertexOffset;
        gi._IndexOffset  = hdr._IndexOffset;
        gi._IndexCount   = hdr._IndexCount;
        gi._Visible      = ( si._Visible && ( hdr._IndexCount > 0u ) ) ? 1u : 0u;
      }
      else
      {
        gi._Visible = 0u;
      }

      _CpuInstances[i] = gi;
    }

    _InstancesDirty    = true;
    oOutNeedTlasUpdate = !oOutNeedFullAccelBuild;
  }

  // 5b. Water surfaces & fallback instance flags (bit 3 = WaterFallbackInstance)
  SyncWaterSurfaces(iScene);

  // 6. Lights
  if ( dirtyLights || ( _BaseCpuLights.size() != static_cast<size_t>(std::max(0, srcLightCnt)) ) )
  {
    _BaseCpuLights.clear();
    _BaseCpuLights.reserve(static_cast<size_t>(std::max(0, srcLightCnt)));
    for ( int i = 0; i < srcLightCnt; ++i )
    {
      const RTRT::Light * sl = iScene.GetLight(static_cast<unsigned int>(i));
      if ( !sl )
        continue;

      GpuLightData gl;
      gl._Position[0] = sl->_Pos.x;
      gl._Position[1] = sl->_Pos.y;
      gl._Position[2] = sl->_Pos.z;
      gl._Type        = static_cast<uint32_t>(std::max(0, static_cast<int>(sl->_Type + 0.5f)));
      gl._Emission[0] = sl->_Emission.x;
      gl._Emission[1] = sl->_Emission.y;
      gl._Emission[2] = sl->_Emission.z;
      gl._Intensity   = sl->_Intensity;
      gl._DirU[0]     = sl->_DirU.x;
      gl._DirU[1]     = sl->_DirU.y;
      gl._DirU[2]     = sl->_DirU.z;
      gl._Radius      = sl->_Radius;
      gl._DirV[0]     = sl->_DirV.x;
      gl._DirV[1]     = sl->_DirV.y;
      gl._DirV[2]     = sl->_DirV.z;
      gl._Area        = sl->_Area;
      _BaseCpuLights.push_back(gl);
    }
    RebuildEffectiveLights();
  }

  FlushGpuBuffers();
  RefreshAddresses();
  return true;
}

// ----------------------------------------------------------------------------
// GPU Compute Skinning Pass Recording
// ----------------------------------------------------------------------------

void GpuScene::SyncWaterSurfaces( const RTRT::Scene & iScene )
{
  _WaterSurfaces = iScene.GetWaterSurfaces();
  bool waterFlagChanged = false;
  for ( size_t i = 0u; i < _CpuInstances.size(); ++i )
  {
    const bool hadFlag = ( (_CpuInstances[i]._Flags & 8u) != 0u );
    bool isWaterFallback = false;
    for ( const RTRT::WaterSurface & ws : _WaterSurfaces )
    {
      if ( ws._Enabled && ( ws._FallbackInstanceID == static_cast<int>(i) ) )
      {
        isWaterFallback = true;
        break;
      }
    }
    if ( hadFlag != isWaterFallback )
    {
      if ( isWaterFallback )
        _CpuInstances[i]._Flags |= 8u;
      else
        _CpuInstances[i]._Flags &= ~8u;
      waterFlagChanged = true;
    }
  }
  if ( waterFlagChanged )
  {
    _InstancesDirty = true;
    FlushGpuBuffers();
    RefreshAddresses();
  }
}

void GpuScene::RecordSkinningPasses( Gpu::RenderGraph & ioGraph )
{
  if ( !_Initialized || !_SkinningPipeline.IsValid() || _PendingSkinJobs.empty() )
    return;

  const Gpu::BufferHandle boneMatrixBuffer = _BoneMatrixRing.Active();
  if ( !_VertexBuffer.IsValid() || !_SkinVertexBuffer.IsValid() || !boneMatrixBuffer.IsValid() )
    return;

  const uint64_t verticesAddr = _Device->GetBufferDeviceAddress(_VertexBuffer);
  const uint64_t skinAddr     = _Device->GetBufferDeviceAddress(_SkinVertexBuffer);
  const uint64_t bonesAddr    = _Device->GetBufferDeviceAddress(boneMatrixBuffer);

  std::vector<SkinJob> jobs = _PendingSkinJobs;
  Gpu::PipelineHandle skinPipe = _SkinningPipeline;

  ioGraph.AddComputePass(
    "GpuSkinning",
    {
      Gpu::PassResourceAccess::ReadBuffer(_SkinVertexBuffer, Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadBuffer(boneMatrixBuffer, Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::WriteBuffer(_VertexBuffer, Gpu::ResourceState::StorageReadWrite)
    },
    [skinPipe, verticesAddr, skinAddr, bonesAddr, jobs]( Gpu::CommandList & ioCmd ) {
      ioCmd.BindPipeline(skinPipe);
      for ( const SkinJob & job : jobs )
      {
        SkinningPushParams push;
        push._VerticesAddr     = verticesAddr;
        push._SkinVerticesAddr = skinAddr;
        push._BoneMatricesAddr = bonesAddr;
        push._SrcVertexOffset  = job._SrcVertexOffset;
        push._SkinVertexOffset = job._SkinVertexOffset;
        push._DstVertexOffset  = job._DstVertexOffset;
        push._VertexCount      = job._VertexCount;
        push._BoneMatrixOffset = job._BoneMatrixOffset;
        push._BoneCount        = job._BoneCount;
        push._InversePoseSeconds = job._InversePoseSeconds;
        push._Compact          = job._Compact ? 1u : 0u;
        if ( job._Compact )
          push._PackedAddr = verticesAddr + uint64_t(job._DstVertexOffset + job._VertexCount) * sizeof(GpuVertex);

        ioCmd.PushConstants(skinPipe, &push, sizeof(push));
        const uint32_t groupCount = ( job._VertexCount + 63u ) / 64u;
        ioCmd.Dispatch(groupCount, 1u, 1u);
      }
    });
}

bool GpuScene::ExecutePendingSkinningImmediate()
{
  if ( !_Initialized || !_Device || !_SkinningPipeline.IsValid() || _PendingSkinJobs.empty() )
    return false;

  if ( !_VertexBuffer.IsValid() || !_SkinVertexBuffer.IsValid() || !_BoneMatrixRing.Active().IsValid() )
    return false;

  Gpu::RenderGraph skinGraph;
  skinGraph.ImportBuffer("MegaVertices", _VertexBuffer, Gpu::ResourceState::TransferDst);
  RecordSkinningPasses(skinGraph);
  skinGraph.Compile();

  const bool ok = _Device->ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
    skinGraph.Execute(*_Device, ioCmd, true);
  });
  if ( ok )
    _PendingSkinJobs.clear();
  return ok;
}

// ----------------------------------------------------------------------------
// Accessors
// ----------------------------------------------------------------------------

uint32_t GpuScene::GetBindlessTextureIndex( Core::TextureHandle iHandle ) const
{
  if ( !_Device || !iHandle.IsValid() )
    return Gpu::Device::kInvalidBindlessIndex;
  auto it = _TextureMap.find(iHandle.ToU64());
  if ( it == _TextureMap.end() )
    return Gpu::Device::kInvalidBindlessIndex;
  return _Device->GetBindlessTextureIndex(it->second);
}

uint32_t GpuScene::GetMeshIndex( Core::MeshHandle iHandle ) const
{
  if ( !iHandle.IsValid() )
    return 0xFFFFFFFFu;
  auto it = _MeshToIndex.find(iHandle.ToU64());
  return ( it != _MeshToIndex.end() ) ? it->second : 0xFFFFFFFFu;
}

uint32_t GpuScene::GetMaterialIndex( Core::MaterialHandle iHandle ) const
{
  if ( !iHandle.IsValid() )
    return 0xFFFFFFFFu;
  auto it = _MaterialToIndex.find(iHandle.ToU64());
  return ( it != _MaterialToIndex.end() ) ? it->second : 0xFFFFFFFFu;
}

uint32_t GpuScene::GetInstanceIndex( Core::EntityHandle iEntity ) const
{
  auto it = _EntityToInstanceSlot.find(iEntity.ToU64());
  if ( ( it == _EntityToInstanceSlot.end() ) || ( it->second >= _CpuInstances.size() ) )
    return 0xFFFFFFFFu;
  return it->second;
}

uint32_t GpuScene::GetInstanceVertexOffset( Core::EntityHandle iEntity ) const
{
  auto it = _EntityToInstanceSlot.find(iEntity.ToU64());
  if ( ( it == _EntityToInstanceSlot.end() ) || ( it->second >= _CpuInstances.size() ) )
    return 0xFFFFFFFFu;
  return _CpuInstances[it->second]._VertexOffset;
}

uint32_t GpuScene::GetInstanceSkinnedVertexCapacity( Core::EntityHandle iEntity ) const
{
  auto it = _EntityToSkinnedVertexCapacity.find(iEntity.ToU64());
  return ( it != _EntityToSkinnedVertexCapacity.end() ) ? it->second : 0u;
}

// ----------------------------------------------------------------------------
// Internal Asset Uploaders
// ----------------------------------------------------------------------------

void GpuScene::UploadTextureAsset( Core::TextureHandle iHandle, const Assets::Texture & iTex )
{
  if ( !iTex.IsValid() )
    return;

  auto oldIt = _TextureMap.find(iHandle.ToU64());
  if ( oldIt != _TextureMap.end() )
  {
    _Device->DestroyTexture(oldIt->second);
    _TextureMap.erase(oldIt);
  }

  Gpu::TextureDesc desc;
  desc._Width  = static_cast<uint32_t>(iTex._Width);
  desc._Height = static_cast<uint32_t>(iTex._Height);
  desc._Usage  = Gpu::TextureUsage::Sampled | Gpu::TextureUsage::TransferDst;
  desc._DebugName = iTex._Name;

  Gpu::TextureHandle gpuTex;
  if ( iTex._IsFloat && ( iTex._Channels == 4 ) )
  {
    desc._Format = Gpu::Format::RGBA32Float;
    gpuTex = _Device->CreateTexture(desc, iTex._PixelsF32.data(), iTex._PixelsF32.size() * sizeof(float));
  }
  else
  {
    desc._Format = Gpu::Format::RGBA8Unorm;
    const std::vector<uint8_t> rgba = ConvertToRgba8(iTex);
    gpuTex = _Device->CreateTexture(desc, rgba.data(), rgba.size());
  }

  if ( gpuTex.IsValid() )
    _TextureMap[iHandle.ToU64()] = gpuTex;
}

void GpuScene::UploadEnvMapAsset( Core::EnvMapHandle iHandle, const Assets::EnvMap & iEnvMap )
{
  if ( !iEnvMap.IsValid() )
    return;

  if ( _EnvMapTexture.IsValid() )
    _Device->DestroyTexture(_EnvMapTexture);
  if ( _EnvMapCdfTexture.IsValid() )
    _Device->DestroyTexture(_EnvMapCdfTexture);

  const size_t pixelCount = static_cast<size_t>(iEnvMap._Width) * static_cast<size_t>(iEnvMap._Height);
  // Upload HDR envmap as RGBA16Float so hardware linear-blit mipmap generation is guaranteed on all Vulkan GPUs
  std::vector<uint16_t> rgba16(pixelCount * 4u, 0x3C00u); // 1.0 in FP16
  for ( size_t i = 0; i < pixelCount; ++i )
  {
    rgba16[i * 4u + 0u] = FloatToHalfNonNegative(iEnvMap._RawRGB[i * 3u + 0u]);
    rgba16[i * 4u + 1u] = FloatToHalfNonNegative(iEnvMap._RawRGB[i * 3u + 1u]);
    rgba16[i * 4u + 2u] = FloatToHalfNonNegative(iEnvMap._RawRGB[i * 3u + 2u]);
    rgba16[i * 4u + 3u] = 0x3C00u;
  }

  Gpu::TextureDesc envDesc;
  envDesc._Width  = static_cast<uint32_t>(iEnvMap._Width);
  envDesc._Height = static_cast<uint32_t>(iEnvMap._Height);
  envDesc._Format = Gpu::Format::RGBA16Float;
  envDesc._Usage  = Gpu::TextureUsage::Sampled | Gpu::TextureUsage::TransferDst;
  envDesc._DebugName = iEnvMap._Name;
  _EnvMapTexture = _Device->CreateTexture(envDesc, rgba16.data(), rgba16.size() * sizeof(uint16_t));

  if ( iEnvMap._CDF.size() == pixelCount )
  {
    Gpu::TextureDesc cdfDesc = envDesc;
    cdfDesc._Format = Gpu::Format::R32Float;
    cdfDesc._DebugName = iEnvMap._Name + "_CDF";
    _EnvMapCdfTexture = _Device->CreateTexture(cdfDesc, iEnvMap._CDF.data(), iEnvMap._CDF.size() * sizeof(float));
  }

  _CurrentEnvMap = iHandle;
}

void GpuScene::AppendMeshAsset( Core::MeshHandle iHandle, const Assets::Mesh & iMesh )
{
  if ( iMesh._Vertices.empty() || iMesh._Indices.empty() )
    return;

  const uint32_t vertexOffset = static_cast<uint32_t>(_CpuVertices.size());
  const uint32_t indexOffset  = static_cast<uint32_t>(_CpuIndices.size());
  const bool hasSkinning      = iMesh.HasSkinning();
  uint32_t skinVertexOffset   = 0xFFFFFFFFu;

  // Check whether indices are 1:1 with vertices (glTF / skinned fast path)
  bool singleIndexed = ( iMesh._Normals.empty() || ( iMesh._Normals.size() == iMesh._Vertices.size() ) )
    && ( iMesh._UVs.empty() || ( iMesh._UVs.size() == iMesh._Vertices.size() ) );
  if ( singleIndexed )
  {
    for ( const Vec3i & idx : iMesh._Indices )
    {
      if ( ( idx.y >= 0 && idx.y != idx.x ) || ( idx.z >= 0 && idx.z != idx.x ) )
      {
        singleIndexed = false;
        break;
      }
    }
  }

  uint32_t vertexCount = 0u;
  if ( singleIndexed )
  {
    vertexCount = static_cast<uint32_t>(iMesh._Vertices.size());
    _CpuVertices.reserve(_CpuVertices.size() + vertexCount);
    for ( uint32_t i = 0; i < vertexCount; ++i )
    {
      GpuVertex v;
      v._PosX = iMesh._Vertices[i].x;
      v._PosY = iMesh._Vertices[i].y;
      v._PosZ = iMesh._Vertices[i].z;
      if ( i < iMesh._Normals.size() )
      {
        v._NormX = iMesh._Normals[i].x;
        v._NormY = iMesh._Normals[i].y;
        v._NormZ = iMesh._Normals[i].z;
      }
      if ( i < iMesh._UVs.size() )
      {
        v._U = iMesh._UVs[i].x;
        v._V = iMesh._UVs[i].y;
      }
      _CpuVertices.push_back(v);
    }

    if ( hasSkinning )
    {
      skinVertexOffset = static_cast<uint32_t>(_CpuSkinVertices.size());
      _CpuSkinVertices.reserve(_CpuSkinVertices.size() + vertexCount);
      for ( uint32_t i = 0; i < vertexCount; ++i )
      {
        GpuSkinVertex sv;
        sv._Joints[0]  = static_cast<uint32_t>(std::max(0, iMesh._Joints[i].x));
        sv._Joints[1]  = static_cast<uint32_t>(std::max(0, iMesh._Joints[i].y));
        sv._Joints[2]  = static_cast<uint32_t>(std::max(0, iMesh._Joints[i].z));
        sv._Joints[3]  = static_cast<uint32_t>(std::max(0, iMesh._Joints[i].w));
        sv._Weights[0] = iMesh._Weights[i].x;
        sv._Weights[1] = iMesh._Weights[i].y;
        sv._Weights[2] = iMesh._Weights[i].z;
        sv._Weights[3] = iMesh._Weights[i].w;
        _CpuSkinVertices.push_back(sv);
      }
      _SkinVertsDirty = true;
    }

    _CpuIndices.reserve(_CpuIndices.size() + iMesh._Indices.size());
    for ( const Vec3i & idx : iMesh._Indices )
      _CpuIndices.push_back(static_cast<uint32_t>(std::max(0, idx.x)));
  }
  else
  {
    // Multi-indexed mesh (e.g. OBJ): expand corners so each vertex has consistent pos/normal/uv
    vertexCount = static_cast<uint32_t>(iMesh._Indices.size());
    _CpuVertices.reserve(_CpuVertices.size() + vertexCount);
    _CpuIndices.reserve(_CpuIndices.size() + vertexCount);
    if ( hasSkinning )
    {
      skinVertexOffset = static_cast<uint32_t>(_CpuSkinVertices.size());
      _CpuSkinVertices.reserve(_CpuSkinVertices.size() + vertexCount);
      _SkinVertsDirty = true;
    }

    for ( uint32_t i = 0; i < vertexCount; ++i )
    {
      const Vec3i & idx = iMesh._Indices[i];
      GpuVertex v;
      if ( ( idx.x >= 0 ) && ( static_cast<size_t>(idx.x) < iMesh._Vertices.size() ) )
      {
        const Vec3 & p = iMesh._Vertices[static_cast<size_t>(idx.x)];
        v._PosX = p.x; v._PosY = p.y; v._PosZ = p.z;
      }
      if ( ( idx.y >= 0 ) && ( static_cast<size_t>(idx.y) < iMesh._Normals.size() ) )
      {
        const Vec3 & n = iMesh._Normals[static_cast<size_t>(idx.y)];
        v._NormX = n.x; v._NormY = n.y; v._NormZ = n.z;
      }
      if ( ( idx.z >= 0 ) && ( static_cast<size_t>(idx.z) < iMesh._UVs.size() ) )
      {
        const Vec2 & uv = iMesh._UVs[static_cast<size_t>(idx.z)];
        v._U = uv.x; v._V = uv.y;
      }
      _CpuVertices.push_back(v);
      _CpuIndices.push_back(i);

      if ( hasSkinning )
      {
        GpuSkinVertex sv;
        if ( ( idx.x >= 0 ) && ( static_cast<size_t>(idx.x) < iMesh._Joints.size() ) )
        {
          const Vec4i & j = iMesh._Joints[static_cast<size_t>(idx.x)];
          const Vec4  & w = iMesh._Weights[static_cast<size_t>(idx.x)];
          sv._Joints[0]  = static_cast<uint32_t>(std::max(0, j.x));
          sv._Joints[1]  = static_cast<uint32_t>(std::max(0, j.y));
          sv._Joints[2]  = static_cast<uint32_t>(std::max(0, j.z));
          sv._Joints[3]  = static_cast<uint32_t>(std::max(0, j.w));
          sv._Weights[0] = w.x; sv._Weights[1] = w.y; sv._Weights[2] = w.z; sv._Weights[3] = w.w;
        }
        _CpuSkinVertices.push_back(sv);
      }
    }
  }

  GpuMeshHeader header;
  header._VertexOffset     = vertexOffset;
  header._VertexCount      = vertexCount;
  header._IndexOffset      = indexOffset;
  header._IndexCount       = static_cast<uint32_t>(iMesh._Indices.size());
  header._SkinVertexOffset = skinVertexOffset;
  header._Flags            = hasSkinning ? 1u : 0u;
  header._BoundsMin[0]     = iMesh._LocalBounds._Low.x;
  header._BoundsMin[1]     = iMesh._LocalBounds._Low.y;
  header._BoundsMin[2]     = iMesh._LocalBounds._Low.z;
  header._BoundsMax[0]     = iMesh._LocalBounds._High.x;
  header._BoundsMax[1]     = iMesh._LocalBounds._High.y;
  header._BoundsMax[2]     = iMesh._LocalBounds._High.z;

  auto it = _MeshToIndex.find(iHandle.ToU64());
  if ( it != _MeshToIndex.end() )
  {
    _CpuMeshHeaders[it->second] = header;
  }
  else
  {
    const uint32_t meshIndex = static_cast<uint32_t>(_CpuMeshHeaders.size());
    _CpuMeshHeaders.push_back(header);
    _MeshToIndex[iHandle.ToU64()] = meshIndex;
  }

  if ( vertexCount > 0u )
    _DirtyVertexSpans.push_back(VertexUploadSpan{ vertexOffset, vertexCount });
  _RequiredVertexBufferBytes = std::max<uint64_t>(
    _RequiredVertexBufferBytes,
    static_cast<uint64_t>(_CpuVertices.size()) * sizeof(GpuVertex));
  _IndicesDirty     = true;
  _MeshHeadersDirty = true;
}

void GpuScene::UploadOrUpdateMaterial( Core::MaterialHandle iHandle, const Assets::Material & iMat )
{
  GpuMaterialData gm;
  gm._Albedo[0]        = iMat._Albedo.x;
  gm._Albedo[1]        = iMat._Albedo.y;
  gm._Albedo[2]        = iMat._Albedo.z;
  gm._Metallic         = iMat._Metallic;

  gm._Emission[0]      = iMat._Emission.x;
  gm._Emission[1]      = iMat._Emission.y;
  gm._Emission[2]      = iMat._Emission.z;
  gm._Roughness        = iMat._Roughness;

  gm._MediumColor[0]   = iMat._MediumColor.x;
  gm._MediumColor[1]   = iMat._MediumColor.y;
  gm._MediumColor[2]   = iMat._MediumColor.z;
  gm._MediumDensity    = iMat._MediumDensity;

  gm._Anisotropic      = iMat._Anisotropic;
  gm._Subsurface       = iMat._Subsurface;
  gm._SpecTint         = iMat._SpecTint;
  gm._Sheen            = iMat._Sheen;

  gm._SheenTint        = iMat._SheenTint;
  gm._Clearcoat        = iMat._Clearcoat;
  gm._ClearcoatGloss   = iMat._ClearcoatGloss;
  gm._SpecTrans        = iMat._SpecTrans;

  gm._IOR              = iMat._IOR;
  gm._Opacity          = iMat._Opacity;
  gm._AlphaCutoff      = iMat._AlphaCutoff;
  gm._Reflectance      = iMat._Reflectance;

  gm._BaseColorTexIdx  = GetBindlessTextureIndex(iMat._BaseColorTex);
  gm._MetalRoughTexIdx = GetBindlessTextureIndex(iMat._MetallicRoughnessTex);
  gm._NormalTexIdx     = GetBindlessTextureIndex(iMat._NormalMapTex);
  gm._EmissionTexIdx   = GetBindlessTextureIndex(iMat._EmissionMapTex);

  gm._AlphaMode        = static_cast<uint32_t>(iMat._AlphaMode);
  gm._MediumType       = static_cast<uint32_t>(iMat._MediumType);
  gm._MediumAnisotropy = iMat._MediumAnisotropy;
  const uint32_t aoStrengthU8 = static_cast<uint32_t>(
    std::lround(std::clamp(iMat._OcclusionStrength, 0.0f, 1.0f) * 255.0f));
  gm._Flags            = ( iMat._UseOrmOcclusion ? kGpuMaterialFlag_UseOrmOcclusion : 0u )
                       | ( ( aoStrengthU8 & 0xFFu ) << 8u );

  auto it = _MaterialToIndex.find(iHandle.ToU64());
  if ( it != _MaterialToIndex.end() )
  {
    _CpuMaterials[it->second] = gm;
  }
  else
  {
    const uint32_t matIdx = static_cast<uint32_t>(_CpuMaterials.size());
    _CpuMaterials.push_back(gm);
    _MaterialToIndex[iHandle.ToU64()] = matIdx;
  }

  _MaterialsDirty = true;
}

// ----------------------------------------------------------------------------
// GPU Buffer Management
// ----------------------------------------------------------------------------

bool GpuScene::EnsureBufferCapacity(
  Gpu::BufferHandle & ioBuffer,
  uint64_t &          ioCapacityBytes,
  uint64_t            iRequiredBytes,
  Gpu::BufferUsage    iUsage,
  Gpu::MemoryUsage    iMemUsage )
{
  if ( iRequiredBytes == 0u )
    return true;

  if ( ioBuffer.IsValid() && ( ioCapacityBytes >= iRequiredBytes ) )
    return true;

  if ( ioBuffer.IsValid() )
  {
    _Device->WaitIdle();
    _Device->DestroyBuffer(ioBuffer);
  }

  uint64_t newCap = std::max<uint64_t>(256u, ioCapacityBytes * 2u);
  while ( newCap < iRequiredBytes )
    newCap *= 2u;

  Gpu::BufferDesc desc;
  desc._Size        = newCap;
  desc._Usage       = iUsage | Gpu::BufferUsage::TransferSrc | Gpu::BufferUsage::TransferDst | Gpu::BufferUsage::ShaderDeviceAddress;
  desc._MemoryUsage = iMemUsage;

  ioBuffer = _Device->CreateBuffer(desc);
  if ( !ioBuffer.IsValid() )
  {
    ioCapacityBytes = 0u;
    return false;
  }

  ioCapacityBytes = newCap;
  return true;
}

bool GpuScene::EnsureVertexBufferCapacityPreservingGpu( uint64_t iRequiredBytes )
{
  if ( iRequiredBytes == 0u )
    return true;

  if ( _VertexBuffer.IsValid() && ( _VertexCapacityBytes >= iRequiredBytes ) )
    return true;

  uint64_t newCap = std::max<uint64_t>(16ull * 1024ull * 1024ull, _VertexCapacityBytes * 2u);
  while ( newCap < iRequiredBytes )
    newCap *= 2u;

  Gpu::BufferDesc desc;
  desc._Size        = newCap;
  desc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::Vertex | Gpu::BufferUsage::AccelStructInput
                    | Gpu::BufferUsage::TransferSrc | Gpu::BufferUsage::TransferDst | Gpu::BufferUsage::ShaderDeviceAddress;
  desc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;

  const Gpu::BufferHandle newBuf = _Device->CreateBuffer(desc);
  if ( !newBuf.IsValid() )
    return false;

  if ( _VertexBuffer.IsValid() )
  {
    const uint64_t copyBytes = std::min(_VertexCapacityBytes, newCap);
    _Device->WaitIdle();
    _Device->ExecuteImmediate([&]( Gpu::CommandList & ioCmd )
    {
      ioCmd.CopyBuffer(_VertexBuffer, newBuf, copyBytes, 0u, 0u);
      ioCmd.FullMemoryBarrier();
    });
    _Device->DestroyBuffer(_VertexBuffer);
  }

  _VertexBuffer        = newBuf;
  _VertexCapacityBytes = newCap;
  return true;
}

bool GpuScene::UploadRingBuffer(
  RingBuffer &     ioRing,
  const void *     iData,
  uint64_t         iBytes,
  Gpu::BufferUsage iUsage )
{
  if ( !_Device || !iData || ( iBytes == 0u ) )
    return false;

  ioRing._ActiveSlot = ( ioRing._ActiveSlot + 1u ) % kBufferRingSize;
  Gpu::BufferHandle & slotBuf = ioRing._Buffers[ioRing._ActiveSlot];
  uint64_t &          slotCap = ioRing._Capacities[ioRing._ActiveSlot];

  if ( !EnsureBufferCapacity(slotBuf, slotCap, iBytes, iUsage, Gpu::MemoryUsage::CpuToGpu) )
    return false;

  return _Device->UploadBuffer(slotBuf, iData, static_cast<size_t>(iBytes));
}

void GpuScene::DestroyRingBuffer( RingBuffer & ioRing )
{
  if ( _Device && _Device->IsInitialized() )
  {
    for ( uint32_t i = 0u; i < kBufferRingSize; ++i )
    {
      if ( ioRing._Buffers[i].IsValid() )
        _Device->DestroyBuffer(ioRing._Buffers[i]);
      ioRing._Buffers[i]    = Gpu::BufferHandle::Invalid();
      ioRing._Capacities[i] = 0u;
    }
  }
  ioRing._ActiveSlot = 0u;
}

void GpuScene::FlushGpuBuffers()
{
  const Gpu::BufferUsage geomUsage = Gpu::BufferUsage::Storage | Gpu::BufferUsage::Vertex | Gpu::BufferUsage::AccelStructInput;
  const Gpu::BufferUsage idxUsage  = Gpu::BufferUsage::Storage | Gpu::BufferUsage::Index  | Gpu::BufferUsage::AccelStructInput;
  const Gpu::BufferUsage ssboUsage = Gpu::BufferUsage::Storage;

  if ( _VerticesDirty && !_CpuVertices.empty() )
  {
    const uint64_t bytes = _CpuVertices.size() * sizeof(GpuVertex);
    if ( EnsureBufferCapacity(_VertexBuffer, _VertexCapacityBytes, bytes, geomUsage, Gpu::MemoryUsage::GpuOnly) )
      _Device->UploadBuffer(_VertexBuffer, _CpuVertices.data(), static_cast<size_t>(bytes));
    _VerticesDirty = false;
    _DirtyVertexSpans.clear();
    _RequiredVertexBufferBytes = bytes;
  }
  else
  {
    const uint64_t reqBytes = std::max<uint64_t>(
      _RequiredVertexBufferBytes,
      static_cast<uint64_t>(_CpuVertices.size()) * sizeof(GpuVertex));
    if ( ( reqBytes > _VertexCapacityBytes ) || !_DirtyVertexSpans.empty() )
    {
      if ( EnsureVertexBufferCapacityPreservingGpu(reqBytes) && !_DirtyVertexSpans.empty() )
      {
        std::sort(_DirtyVertexSpans.begin(), _DirtyVertexSpans.end(),
          []( const VertexUploadSpan & iA, const VertexUploadSpan & iB ) { return iA._Offset < iB._Offset; });

        uint32_t curOff = _DirtyVertexSpans[0]._Offset;
        uint32_t curCnt = _DirtyVertexSpans[0]._Count;
        for ( size_t si = 1u; si < _DirtyVertexSpans.size(); ++si )
        {
          const VertexUploadSpan & next = _DirtyVertexSpans[si];
          const uint32_t curEnd = curOff + curCnt;
          if ( next._Offset <= curEnd )
          {
            const uint32_t nextEnd = next._Offset + next._Count;
            if ( nextEnd > curEnd )
              curCnt = nextEnd - curOff;
          }
          else
          {
            _Device->UploadBuffer(
              _VertexBuffer,
              &_CpuVertices[curOff],
              static_cast<size_t>(curCnt) * sizeof(GpuVertex),
              static_cast<size_t>(curOff) * sizeof(GpuVertex));
            curOff = next._Offset;
            curCnt = next._Count;
          }
        }
        _Device->UploadBuffer(
          _VertexBuffer,
          &_CpuVertices[curOff],
          static_cast<size_t>(curCnt) * sizeof(GpuVertex),
          static_cast<size_t>(curOff) * sizeof(GpuVertex));
        _DirtyVertexSpans.clear();
      }
    }
  }

  if ( _IndicesDirty && !_CpuIndices.empty() )
  {
    const uint64_t bytes = _CpuIndices.size() * sizeof(uint32_t);
    if ( EnsureBufferCapacity(_IndexBuffer, _IndexCapacityBytes, bytes, idxUsage, Gpu::MemoryUsage::GpuOnly) )
      _Device->UploadBuffer(_IndexBuffer, _CpuIndices.data(), static_cast<size_t>(bytes));
    _IndicesDirty = false;
  }

  if ( _SkinVertsDirty && !_CpuSkinVertices.empty() )
  {
    const uint64_t bytes = _CpuSkinVertices.size() * sizeof(GpuSkinVertex);
    if ( EnsureBufferCapacity(_SkinVertexBuffer, _SkinVertexCapacityBytes, bytes, ssboUsage, Gpu::MemoryUsage::GpuOnly) )
      _Device->UploadBuffer(_SkinVertexBuffer, _CpuSkinVertices.data(), static_cast<size_t>(bytes));
    _SkinVertsDirty = false;
  }

  if ( _MeshHeadersDirty && !_CpuMeshHeaders.empty() )
  {
    const uint64_t bytes = _CpuMeshHeaders.size() * sizeof(GpuMeshHeader);
    UploadRingBuffer(_MeshHeaderRing, _CpuMeshHeaders.data(), bytes, ssboUsage);
    _MeshHeadersDirty = false;
  }

  if ( _MaterialsDirty && !_CpuMaterials.empty() )
  {
    const uint64_t bytes = _CpuMaterials.size() * sizeof(GpuMaterialData);
    UploadRingBuffer(_MaterialRing, _CpuMaterials.data(), bytes, ssboUsage);
    _MaterialsDirty = false;
  }

  if ( _InstancesDirty && !_CpuInstances.empty() )
  {
    const uint64_t bytes = _CpuInstances.size() * sizeof(GpuInstanceData);
    UploadRingBuffer(_InstanceRing, _CpuInstances.data(), bytes, ssboUsage);
    _InstancesDirty = false;
  }

  if ( _LightsDirty && !_CpuLights.empty() )
  {
    const uint64_t bytes = _CpuLights.size() * sizeof(GpuLightData);
    UploadRingBuffer(_LightRing, _CpuLights.data(), bytes, ssboUsage);
    _LightsDirty = false;
  }

  if ( !_CpuBoneMatrices.empty() )
  {
    const uint64_t bytes = _CpuBoneMatrices.size() * sizeof(Mat4x4);
    UploadRingBuffer(_BoneMatrixRing, _CpuBoneMatrices.data(), bytes, ssboUsage);
  }
}

void GpuScene::RefreshAddresses()
{
  if ( !_Device )
    return;

  const Gpu::BufferHandle meshHeaderBuf = _MeshHeaderRing.Active();
  const Gpu::BufferHandle materialBuf   = _MaterialRing.Active();
  const Gpu::BufferHandle instanceBuf   = _InstanceRing.Active();
  const Gpu::BufferHandle lightBuf      = _LightRing.Active();

  _Addresses._VerticesAddr      = _VertexBuffer.IsValid()     ? _Device->GetBufferDeviceAddress(_VertexBuffer)     : 0u;
  _Addresses._IndicesAddr       = _IndexBuffer.IsValid()      ? _Device->GetBufferDeviceAddress(_IndexBuffer)      : 0u;
  _Addresses._SkinVerticesAddr  = _SkinVertexBuffer.IsValid() ? _Device->GetBufferDeviceAddress(_SkinVertexBuffer) : 0u;
  _Addresses._MeshHeadersAddr   = meshHeaderBuf.IsValid()     ? _Device->GetBufferDeviceAddress(meshHeaderBuf)     : 0u;
  _Addresses._MaterialsAddr     = materialBuf.IsValid()       ? _Device->GetBufferDeviceAddress(materialBuf)       : 0u;
  _Addresses._InstancesAddr     = instanceBuf.IsValid()       ? _Device->GetBufferDeviceAddress(instanceBuf)       : 0u;
  _Addresses._LightsAddr        = lightBuf.IsValid()          ? _Device->GetBufferDeviceAddress(lightBuf)          : 0u;

  _Addresses._InstanceCount     = static_cast<uint32_t>(_CpuInstances.size());
  _Addresses._MaterialCount     = static_cast<uint32_t>(_CpuMaterials.size());
  _Addresses._LightCount        = static_cast<uint32_t>(_CpuLights.size());
  _Addresses._EnvMapTexIdx      = _EnvMapTexture.IsValid()    ? _Device->GetBindlessTextureIndex(_EnvMapTexture)    : Gpu::Device::kInvalidBindlessIndex;
  _Addresses._EnvMapCdfTexIdx   = _EnvMapCdfTexture.IsValid() ? _Device->GetBindlessTextureIndex(_EnvMapCdfTexture) : Gpu::Device::kInvalidBindlessIndex;
  _Addresses._DefaultSamplerIdx = _DefaultSampler.IsValid()   ? _Device->GetBindlessSamplerIndex(_DefaultSampler)   : 0u;
}

void GpuScene::RebuildEffectiveLights()
{
  _CpuLights.clear();
  _CpuLights.reserve(_BaseCpuLights.size() + ( _HasInjectedSunLight ? 1u : 0u ));
  if ( _HasInjectedSunLight )
    _CpuLights.push_back(_InjectedSunLight);
  _CpuLights.insert(_CpuLights.end(), _BaseCpuLights.begin(), _BaseCpuLights.end());
  _LightsDirty = true;
}

void GpuScene::SetInjectedSunLight( const RTRT::Light * iSunLight )
{
  if ( !iSunLight )
  {
    if ( !_HasInjectedSunLight )
      return;
    _HasInjectedSunLight = false;
    RebuildEffectiveLights();
    FlushGpuBuffers();
    RefreshAddresses();
    return;
  }

  GpuLightData gl;
  gl._Position[0] = iSunLight->_Pos.x;
  gl._Position[1] = iSunLight->_Pos.y;
  gl._Position[2] = iSunLight->_Pos.z;
  gl._Type        = static_cast<uint32_t>(std::max(0, static_cast<int>(iSunLight->_Type + 0.5f)));
  gl._Emission[0] = iSunLight->_Emission.x;
  gl._Emission[1] = iSunLight->_Emission.y;
  gl._Emission[2] = iSunLight->_Emission.z;
  gl._Intensity   = iSunLight->_Intensity;
  gl._DirU[0]     = iSunLight->_DirU.x;
  gl._DirU[1]     = iSunLight->_DirU.y;
  gl._DirU[2]     = iSunLight->_DirU.z;
  gl._Radius      = iSunLight->_Radius;
  gl._DirV[0]     = iSunLight->_DirV.x;
  gl._DirV[1]     = iSunLight->_DirV.y;
  gl._DirV[2]     = iSunLight->_DirV.z;
  gl._Area        = iSunLight->_Area;

  if ( _HasInjectedSunLight && ( std::memcmp(&_InjectedSunLight, &gl, sizeof(GpuLightData)) == 0 ) )
    return;

  _HasInjectedSunLight = true;
  _InjectedSunLight    = gl;
  RebuildEffectiveLights();
  FlushGpuBuffers();
  RefreshAddresses();
}

} // namespace RTRT::Render
