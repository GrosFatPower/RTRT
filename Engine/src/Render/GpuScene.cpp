#include "RTRT/Render/GpuScene.h"

#include <algorithm>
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
};
static_assert(sizeof(SkinningPushParams) == 48u, "SkinningPushParams layout check");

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
      pipeDesc._Spirv = res._Spirv;
      pipeDesc._EntryPoint = "main";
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
  _CpuLights.clear();
  _CpuBoneMatrices.clear();
  _PendingSkinJobs.clear();

  _MeshToIndex.clear();
  _MaterialToIndex.clear();
  _EntityToInstanceSlot.clear();
  _EntityToSkinnedVertexOffset.clear();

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
    if ( _MeshHeaderBuffer.IsValid() ) _Device->DestroyBuffer(_MeshHeaderBuffer);
    if ( _MaterialBuffer.IsValid() )   _Device->DestroyBuffer(_MaterialBuffer);
    if ( _InstanceBuffer.IsValid() )   _Device->DestroyBuffer(_InstanceBuffer);
    if ( _LightBuffer.IsValid() )      _Device->DestroyBuffer(_LightBuffer);
    if ( _BoneMatrixBuffer.IsValid() ) _Device->DestroyBuffer(_BoneMatrixBuffer);
  }

  _SkinningPipeline = Gpu::PipelineHandle::Invalid();
  _DefaultSampler   = Gpu::SamplerHandle::Invalid();
  _EnvMapTexture    = Gpu::TextureHandle::Invalid();
  _EnvMapCdfTexture = Gpu::TextureHandle::Invalid();
  _CurrentEnvMap    = Core::EnvMapHandle::Invalid();

  _VertexBuffer     = Gpu::BufferHandle::Invalid(); _VertexCapacityBytes     = 0u;
  _IndexBuffer      = Gpu::BufferHandle::Invalid(); _IndexCapacityBytes      = 0u;
  _SkinVertexBuffer = Gpu::BufferHandle::Invalid(); _SkinVertexCapacityBytes = 0u;
  _MeshHeaderBuffer = Gpu::BufferHandle::Invalid(); _MeshHeaderCapacityBytes = 0u;
  _MaterialBuffer   = Gpu::BufferHandle::Invalid(); _MaterialCapacityBytes   = 0u;
  _InstanceBuffer   = Gpu::BufferHandle::Invalid(); _InstanceCapacityBytes   = 0u;
  _LightBuffer      = Gpu::BufferHandle::Invalid(); _LightCapacityBytes      = 0u;
  _BoneMatrixBuffer = Gpu::BufferHandle::Invalid(); _BoneMatrixCapacityBytes = 0u;

  _TextureMap.clear();
  _CpuVertices.clear();
  _CpuIndices.clear();
  _CpuSkinVertices.clear();
  _CpuMeshHeaders.clear();
  _CpuMaterials.clear();
  _CpuInstances.clear();
  _CpuLights.clear();
  _CpuBoneMatrices.clear();
  _PendingSkinJobs.clear();

  _MeshToIndex.clear();
  _MaterialToIndex.clear();
  _EntityToInstanceSlot.clear();
  _EntityToSkinnedVertexOffset.clear();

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
  for ( Core::EntityHandle removed : iPacket._RemovedInstances )
  {
    auto it = _EntityToInstanceSlot.find(removed.ToU64());
    if ( it != _EntityToInstanceSlot.end() )
    {
      _CpuInstances[it->second]._Visible = 0u;
      _EntityToInstanceSlot.erase(it);
      _InstancesDirty = true;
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
      _EntityToInstanceSlot[delta._Entity.ToU64()] = slot;
    }

    uint32_t vertexOffset = header._VertexOffset;
    bool isSkinned = false;

    if ( delta._HasSkinnedPose && iWorld && ( header._SkinVertexOffset != 0xFFFFFFFFu ) && ( header._VertexCount > 0u ) )
    {
      const World::SkinInstanceComponent * skin = iWorld->GetSkinInstance(delta._Entity);
      if ( skin && !skin->_JointMatrices.empty() )
      {
        uint32_t skinnedOffset = 0u;
        auto skinIt = _EntityToSkinnedVertexOffset.find(delta._Entity.ToU64());
        if ( skinIt != _EntityToSkinnedVertexOffset.end() )
        {
          skinnedOffset = skinIt->second;
        }
        else
        {
          skinnedOffset = static_cast<uint32_t>(_CpuVertices.size());
          _CpuVertices.resize(_CpuVertices.size() + header._VertexCount);
          _EntityToSkinnedVertexOffset[delta._Entity.ToU64()] = skinnedOffset;
          _VerticesDirty = true;
        }

        const uint32_t boneOffset = static_cast<uint32_t>(_CpuBoneMatrices.size());
        _CpuBoneMatrices.insert(_CpuBoneMatrices.end(), skin->_JointMatrices.begin(), skin->_JointMatrices.end());

        SkinJob job;
        job._SrcVertexOffset  = header._VertexOffset;
        job._SkinVertexOffset = header._SkinVertexOffset;
        job._DstVertexOffset  = skinnedOffset;
        job._VertexCount      = header._VertexCount;
        job._BoneMatrixOffset = boneOffset;
        job._BoneCount        = static_cast<uint32_t>(skin->_JointMatrices.size());
        _PendingSkinJobs.push_back(job);

        vertexOffset = skinnedOffset;
        isSkinned = true;
      }
    }

    GpuInstanceData & inst = _CpuInstances[slot];
    inst._WorldMatrix     = delta._WorldMatrix;
    inst._PrevWorldMatrix = delta._PrevWorldMatrix;
    inst._MeshIndex       = meshIdx;
    inst._MaterialIndex   = ( matIdx != 0xFFFFFFFFu ) ? matIdx : 0u;
    inst._VertexOffset    = vertexOffset;
    inst._IndexOffset     = header._IndexOffset;
    inst._IndexCount      = header._IndexCount;
    inst._Visible         = delta._Visible ? 1u : 0u;
    inst._RayTraceMask    = delta._RayTraceMask;
    inst._Flags           = ( delta._CastShadow ? 1u : 0u ) | ( isSkinned ? 2u : 0u );
    _InstancesDirty = true;
  }

  // 6. Lights -> GpuLightData SSBO
  if ( iPacket._LightsDirty )
  {
    _CpuLights.clear();
    _CpuLights.reserve(iPacket._Lights.size());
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

      _CpuLights.push_back(gl);
    }
    _LightsDirty = true;
  }

  FlushGpuBuffers();
  RefreshAddresses();
  return true;
}

// ----------------------------------------------------------------------------
// GPU Compute Skinning Pass Recording
// ----------------------------------------------------------------------------

void GpuScene::RecordSkinningPasses( Gpu::RenderGraph & ioGraph )
{
  if ( !_Initialized || !_SkinningPipeline.IsValid() || _PendingSkinJobs.empty() )
    return;

  if ( !_VertexBuffer.IsValid() || !_SkinVertexBuffer.IsValid() || !_BoneMatrixBuffer.IsValid() )
    return;

  const uint64_t verticesAddr = _Device->GetBufferDeviceAddress(_VertexBuffer);
  const uint64_t skinAddr     = _Device->GetBufferDeviceAddress(_SkinVertexBuffer);
  const uint64_t bonesAddr    = _Device->GetBufferDeviceAddress(_BoneMatrixBuffer);

  std::vector<SkinJob> jobs = _PendingSkinJobs;
  Gpu::PipelineHandle skinPipe = _SkinningPipeline;

  ioGraph.AddComputePass(
    "GpuSkinning",
    {
      Gpu::PassResourceAccess::ReadBuffer(_SkinVertexBuffer, Gpu::ResourceState::ShaderRead),
      Gpu::PassResourceAccess::ReadBuffer(_BoneMatrixBuffer, Gpu::ResourceState::ShaderRead),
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

        ioCmd.PushConstants(skinPipe, &push, sizeof(push));
        const uint32_t groupCount = ( job._VertexCount + 63u ) / 64u;
        ioCmd.Dispatch(groupCount, 1u, 1u);
      }
    });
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

uint32_t GpuScene::GetInstanceVertexOffset( Core::EntityHandle iEntity ) const
{
  auto it = _EntityToInstanceSlot.find(iEntity.ToU64());
  if ( ( it == _EntityToInstanceSlot.end() ) || ( it->second >= _CpuInstances.size() ) )
    return 0xFFFFFFFFu;
  return _CpuInstances[it->second]._VertexOffset;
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
  std::vector<float> rgba(pixelCount * 4u, 1.0f);
  for ( size_t i = 0; i < pixelCount; ++i )
  {
    rgba[i * 4u + 0u] = iEnvMap._RawRGB[i * 3u + 0u];
    rgba[i * 4u + 1u] = iEnvMap._RawRGB[i * 3u + 1u];
    rgba[i * 4u + 2u] = iEnvMap._RawRGB[i * 3u + 2u];
    rgba[i * 4u + 3u] = 1.0f;
  }

  Gpu::TextureDesc envDesc;
  envDesc._Width  = static_cast<uint32_t>(iEnvMap._Width);
  envDesc._Height = static_cast<uint32_t>(iEnvMap._Height);
  envDesc._Format = Gpu::Format::RGBA32Float;
  envDesc._Usage  = Gpu::TextureUsage::Sampled | Gpu::TextureUsage::TransferDst;
  envDesc._DebugName = iEnvMap._Name;
  _EnvMapTexture = _Device->CreateTexture(envDesc, rgba.data(), rgba.size() * sizeof(float));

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

  _VerticesDirty    = true;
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
  gm._Flags            = 0u;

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
    _Device->DestroyBuffer(ioBuffer);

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
    if ( EnsureBufferCapacity(_MeshHeaderBuffer, _MeshHeaderCapacityBytes, bytes, ssboUsage, Gpu::MemoryUsage::GpuOnly) )
      _Device->UploadBuffer(_MeshHeaderBuffer, _CpuMeshHeaders.data(), static_cast<size_t>(bytes));
    _MeshHeadersDirty = false;
  }

  if ( _MaterialsDirty && !_CpuMaterials.empty() )
  {
    const uint64_t bytes = _CpuMaterials.size() * sizeof(GpuMaterialData);
    if ( EnsureBufferCapacity(_MaterialBuffer, _MaterialCapacityBytes, bytes, ssboUsage, Gpu::MemoryUsage::GpuOnly) )
      _Device->UploadBuffer(_MaterialBuffer, _CpuMaterials.data(), static_cast<size_t>(bytes));
    _MaterialsDirty = false;
  }

  if ( _InstancesDirty && !_CpuInstances.empty() )
  {
    const uint64_t bytes = _CpuInstances.size() * sizeof(GpuInstanceData);
    if ( EnsureBufferCapacity(_InstanceBuffer, _InstanceCapacityBytes, bytes, ssboUsage, Gpu::MemoryUsage::GpuOnly) )
      _Device->UploadBuffer(_InstanceBuffer, _CpuInstances.data(), static_cast<size_t>(bytes));
    _InstancesDirty = false;
  }

  if ( _LightsDirty && !_CpuLights.empty() )
  {
    const uint64_t bytes = _CpuLights.size() * sizeof(GpuLightData);
    if ( EnsureBufferCapacity(_LightBuffer, _LightCapacityBytes, bytes, ssboUsage, Gpu::MemoryUsage::GpuOnly) )
      _Device->UploadBuffer(_LightBuffer, _CpuLights.data(), static_cast<size_t>(bytes));
    _LightsDirty = false;
  }

  if ( !_CpuBoneMatrices.empty() )
  {
    const uint64_t bytes = _CpuBoneMatrices.size() * sizeof(Mat4x4);
    if ( EnsureBufferCapacity(_BoneMatrixBuffer, _BoneMatrixCapacityBytes, bytes, ssboUsage, Gpu::MemoryUsage::CpuToGpu) )
      _Device->UploadBuffer(_BoneMatrixBuffer, _CpuBoneMatrices.data(), static_cast<size_t>(bytes));
  }
}

void GpuScene::RefreshAddresses()
{
  if ( !_Device )
    return;

  _Addresses._VerticesAddr      = _VertexBuffer.IsValid()     ? _Device->GetBufferDeviceAddress(_VertexBuffer)     : 0u;
  _Addresses._IndicesAddr       = _IndexBuffer.IsValid()      ? _Device->GetBufferDeviceAddress(_IndexBuffer)      : 0u;
  _Addresses._SkinVerticesAddr  = _SkinVertexBuffer.IsValid() ? _Device->GetBufferDeviceAddress(_SkinVertexBuffer) : 0u;
  _Addresses._MeshHeadersAddr   = _MeshHeaderBuffer.IsValid() ? _Device->GetBufferDeviceAddress(_MeshHeaderBuffer) : 0u;
  _Addresses._MaterialsAddr     = _MaterialBuffer.IsValid()   ? _Device->GetBufferDeviceAddress(_MaterialBuffer)   : 0u;
  _Addresses._InstancesAddr     = _InstanceBuffer.IsValid()   ? _Device->GetBufferDeviceAddress(_InstanceBuffer)   : 0u;
  _Addresses._LightsAddr        = _LightBuffer.IsValid()      ? _Device->GetBufferDeviceAddress(_LightBuffer)      : 0u;

  _Addresses._InstanceCount     = static_cast<uint32_t>(_CpuInstances.size());
  _Addresses._MaterialCount     = static_cast<uint32_t>(_CpuMaterials.size());
  _Addresses._LightCount        = static_cast<uint32_t>(_CpuLights.size());
  _Addresses._EnvMapTexIdx      = _EnvMapTexture.IsValid()    ? _Device->GetBindlessTextureIndex(_EnvMapTexture)    : Gpu::Device::kInvalidBindlessIndex;
  _Addresses._EnvMapCdfTexIdx   = _EnvMapCdfTexture.IsValid() ? _Device->GetBindlessTextureIndex(_EnvMapCdfTexture) : Gpu::Device::kInvalidBindlessIndex;
  _Addresses._DefaultSamplerIdx = _DefaultSampler.IsValid()   ? _Device->GetBindlessSamplerIndex(_DefaultSampler)   : 0u;
}

} // namespace RTRT::Render
