#include "RTRT/Render/GpuAccelStruct.h"
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
#include "Gpu/Vulkan/VulkanInternal.h"
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
#include "Gpu/Metal/MetalInternal.h"
#endif

#include <algorithm>
#include <cstring>
#include <limits>
#include <numeric>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// Internal BVH Builder (Binned SAH / Midpoint Binary BVH)
// ----------------------------------------------------------------------------

namespace
{

struct PrimBounds
{
  Vec3 _Min      = Vec3( std::numeric_limits<float>::max());
  Vec3 _Max      = Vec3(-std::numeric_limits<float>::max());
  Vec3 _Centroid = Vec3(0.0f);
};

inline Vec3 MinVec3( const Vec3 & iA, const Vec3 & iB )
{
  return Vec3(std::min(iA.x, iB.x), std::min(iA.y, iB.y), std::min(iA.z, iB.z));
}

inline Vec3 MaxVec3( const Vec3 & iA, const Vec3 & iB )
{
  return Vec3(std::max(iA.x, iB.x), std::max(iA.y, iB.y), std::max(iA.z, iB.z));
}

void BuildBvhRecursive(
  uint32_t                        iNodeIdx,
  uint32_t                        iFirst,
  uint32_t                        iCount,
  const std::vector<PrimBounds> & iPrims,
  std::vector<uint32_t> &         ioIndices,
  std::vector<GpuBvhNode> &       ioNodes )
{
  Vec3 bMin( std::numeric_limits<float>::max());
  Vec3 bMax(-std::numeric_limits<float>::max());
  Vec3 cMin( std::numeric_limits<float>::max());
  Vec3 cMax(-std::numeric_limits<float>::max());

  for ( uint32_t i = 0u; i < iCount; ++i )
  {
    const PrimBounds & p = iPrims[ioIndices[iFirst + i]];
    bMin = MinVec3(bMin, p._Min);
    bMax = MaxVec3(bMax, p._Max);
    cMin = MinVec3(cMin, p._Centroid);
    cMax = MaxVec3(cMax, p._Centroid);
  }

  ioNodes[iNodeIdx]._Min[0] = bMin.x;
  ioNodes[iNodeIdx]._Min[1] = bMin.y;
  ioNodes[iNodeIdx]._Min[2] = bMin.z;
  ioNodes[iNodeIdx]._Max[0] = bMax.x;
  ioNodes[iNodeIdx]._Max[1] = bMax.y;
  ioNodes[iNodeIdx]._Max[2] = bMax.z;

  if ( iCount <= 2u )
  {
    ioNodes[iNodeIdx]._LeftFirst = iFirst;
    ioNodes[iNodeIdx]._Count     = iCount;
    return;
  }

  const Vec3 extent = cMax - cMin;
  int axis = 0;
  if ( extent.y > extent.x ) axis = 1;
  if ( extent.z > extent[axis] ) axis = 2;

  if ( extent[axis] < 1e-6f )
  {
    ioNodes[iNodeIdx]._LeftFirst = iFirst;
    ioNodes[iNodeIdx]._Count     = iCount;
    return;
  }

  const float splitPos = 0.5f * (cMin[axis] + cMax[axis]);
  auto midIt = std::partition(
    ioIndices.begin() + iFirst,
    ioIndices.begin() + iFirst + iCount,
    [&]( uint32_t iPrimIdx ) { return iPrims[iPrimIdx]._Centroid[axis] < splitPos; });

  uint32_t leftCount = static_cast<uint32_t>(midIt - (ioIndices.begin() + iFirst));
  if ( ( leftCount == 0u ) || ( leftCount == iCount ) )
    leftCount = iCount / 2u;

  const uint32_t leftChildIdx  = static_cast<uint32_t>(ioNodes.size());
  const uint32_t rightChildIdx = leftChildIdx + 1u;
  ioNodes.emplace_back();
  ioNodes.emplace_back();

  ioNodes[iNodeIdx]._LeftFirst = leftChildIdx;
  ioNodes[iNodeIdx]._Count     = 0u;

  BuildBvhRecursive(leftChildIdx,  iFirst,             leftCount,          iPrims, ioIndices, ioNodes);
  BuildBvhRecursive(rightChildIdx, iFirst + leftCount, iCount - leftCount, iPrims, ioIndices, ioNodes);
}

void TransformAabb( const Mat4x4 & iMatrix, const Vec3 & iMin, const Vec3 & iMax, Vec3 & oMin, Vec3 & oMax )
{
  oMin = Vec3( std::numeric_limits<float>::max());
  oMax = Vec3(-std::numeric_limits<float>::max());

  for ( int corner = 0; corner < 8; ++corner )
  {
    const Vec3 p(
      (corner & 1) ? iMax.x : iMin.x,
      (corner & 2) ? iMax.y : iMin.y,
      (corner & 4) ? iMax.z : iMin.z);
    const Vec3 wp = Vec3(iMatrix * Vec4(p, 1.0f));
    oMin = MinVec3(oMin, wp);
    oMax = MaxVec3(oMax, wp);
  }
}

} // namespace

// ----------------------------------------------------------------------------
// Hardware RT PIMPL (VK_KHR_acceleration_structure)
// ----------------------------------------------------------------------------

struct GpuAccelStruct::HwImpl
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  struct HwBlasEntry
  {
    VkAccelerationStructureKHR _Handle        = VK_NULL_HANDLE;
    Gpu::BufferHandle          _Buffer;
    uint64_t                   _DeviceAddress = 0u;
  };

  std::vector<HwBlasEntry>   _BlasEntries;
  std::vector<uint32_t>      _InstanceExactBlasSlot;
  VkAccelerationStructureKHR _TlasHandle                = VK_NULL_HANDLE;
  Gpu::BufferHandle          _TlasBuffer;
  uint64_t                   _TlasBufferCapacityBytes   = 0u;
  uint64_t                   _TlasDeviceAddress         = 0u;

  Gpu::BufferHandle          _TlasInstanceBuffer;
  uint64_t                   _TlasInstanceCapacityBytes = 0u;
  Gpu::BufferHandle          _TlasScratchBuffer;
  uint64_t                   _TlasScratchCapacityBytes  = 0u;

  void DestroyTlas( Gpu::Device & iDevice )
  {
    if ( _TlasHandle != VK_NULL_HANDLE )
    {
      vkDestroyAccelerationStructureKHR(iDevice.GetImpl()->_Device, _TlasHandle, nullptr);
      _TlasHandle = VK_NULL_HANDLE;
    }
    if ( _TlasBuffer.IsValid() )
    {
      iDevice.DestroyBuffer(_TlasBuffer);
      _TlasBuffer = Gpu::BufferHandle::Invalid();
    }
    if ( _TlasInstanceBuffer.IsValid() )
    {
      iDevice.DestroyBuffer(_TlasInstanceBuffer);
      _TlasInstanceBuffer = Gpu::BufferHandle::Invalid();
    }
    if ( _TlasScratchBuffer.IsValid() )
    {
      iDevice.DestroyBuffer(_TlasScratchBuffer);
      _TlasScratchBuffer = Gpu::BufferHandle::Invalid();
    }
    _TlasBufferCapacityBytes   = 0u;
    _TlasInstanceCapacityBytes = 0u;
    _TlasScratchCapacityBytes  = 0u;
    _TlasDeviceAddress         = 0u;
  }

  void DestroyBlas( Gpu::Device & iDevice )
  {
    for ( HwBlasEntry & entry : _BlasEntries )
    {
      if ( entry._Handle != VK_NULL_HANDLE )
        vkDestroyAccelerationStructureKHR(iDevice.GetImpl()->_Device, entry._Handle, nullptr);
      if ( entry._Buffer.IsValid() )
        iDevice.DestroyBuffer(entry._Buffer);
    }
    _BlasEntries.clear();
    _InstanceExactBlasSlot.clear();
  }

  void DestroyAll( Gpu::Device & iDevice )
  {
    DestroyTlas(iDevice);
    DestroyBlas(iDevice);
  }
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
  std::vector<MTL::AccelerationStructure *> _BlasEntries;
  std::vector<uint32_t>                     _InstanceExactBlasSlot;
  MTL::AccelerationStructure *              _Tlas                      = nullptr;
  uint64_t                                  _TlasCapacityBytes         = 0u;
  MTL::Buffer *                             _TlasInstanceBuffer        = nullptr;
  uint64_t                                  _TlasInstanceCapacityBytes = 0u;
  MTL::Buffer *                             _TlasScratchBuffer         = nullptr;
  uint64_t                                  _TlasScratchCapacityBytes  = 0u;

  void DestroyTlas( Gpu::Device & iDevice )
  {
    if ( iDevice.IsInitialized() && iDevice.GetImpl() )
      iDevice.GetImpl()->UpdateBindlessTlas(nullptr, {});

    if ( _Tlas )
    {
      _Tlas->release();
      _Tlas = nullptr;
    }
    if ( _TlasInstanceBuffer )
    {
      _TlasInstanceBuffer->release();
      _TlasInstanceBuffer = nullptr;
    }
    if ( _TlasScratchBuffer )
    {
      _TlasScratchBuffer->release();
      _TlasScratchBuffer = nullptr;
    }
    _TlasCapacityBytes         = 0u;
    _TlasInstanceCapacityBytes = 0u;
    _TlasScratchCapacityBytes  = 0u;
  }

  void DestroyBlas( Gpu::Device & iDevice )
  {
    (void)iDevice;
    for ( MTL::AccelerationStructure * blas : _BlasEntries )
    {
      if ( blas )
        blas->release();
    }
    _BlasEntries.clear();
    _InstanceExactBlasSlot.clear();
  }

  void DestroyAll( Gpu::Device & iDevice )
  {
    DestroyTlas(iDevice);
    DestroyBlas(iDevice);
  }
#endif
};

// ----------------------------------------------------------------------------
// Lifecycle
// ----------------------------------------------------------------------------

GpuAccelStruct::GpuAccelStruct()
  : _Hw(std::make_unique<HwImpl>())
{
}

GpuAccelStruct::~GpuAccelStruct()
{
  Shutdown();
}

bool GpuAccelStruct::Initialize( Gpu::Device & iDevice, std::string * oError )
{
  if ( !iDevice.IsInitialized() )
  {
    if ( oError )
      *oError = "GpuAccelStruct::Initialize failed: Gpu::Device is not initialized.";
    return false;
  }

  Shutdown();
  _Device = &iDevice;
  _Initialized = true;
  return true;
}

void GpuAccelStruct::Shutdown()
{
  if ( _Device && _Device->IsInitialized() )
  {
    _Device->WaitIdle();

#if ( defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN ) || ( defined(RTRT_HAS_METAL) && RTRT_HAS_METAL )
    if ( _Hw )
      _Hw->DestroyAll(*_Device);
#endif

    if ( _BlasNodesBuffer.IsValid() )       _Device->DestroyBuffer(_BlasNodesBuffer);
    if ( _BlasTriIndicesBuffer.IsValid() )  _Device->DestroyBuffer(_BlasTriIndicesBuffer);
    if ( _TlasNodesBuffer.IsValid() )       _Device->DestroyBuffer(_TlasNodesBuffer);
    if ( _TlasInstIndicesBuffer.IsValid() ) _Device->DestroyBuffer(_TlasInstIndicesBuffer);
    if ( _BvhInstancesBuffer.IsValid() )    _Device->DestroyBuffer(_BvhInstancesBuffer);
  }

  _BlasNodesBuffer       = Gpu::BufferHandle::Invalid();
  _BlasTriIndicesBuffer  = Gpu::BufferHandle::Invalid();
  _TlasNodesBuffer       = Gpu::BufferHandle::Invalid();
  _TlasInstIndicesBuffer = Gpu::BufferHandle::Invalid();
  _BvhInstancesBuffer    = Gpu::BufferHandle::Invalid();

  _ComputeBlasDirty      = false;
  _HasExactHwSkinnedBlas = false;
  _MeshBlasRanges.clear();
  _InstanceExactComputeBlas.clear();
  _CpuBlasNodes.clear();
  _CpuBlasTriIndices.clear();
  _CpuTlasNodes.clear();
  _CpuTlasInstIndices.clear();
  _CpuBvhInstances.clear();
  _ComputeAddresses = GpuComputeBvhAddresses{};

  _Device = nullptr;
  _Initialized = false;
}

// ----------------------------------------------------------------------------
// Build & Update
// ----------------------------------------------------------------------------

bool GpuAccelStruct::Build(
  const GpuScene & iScene,
  std::string *    oError,
  bool             iDeferComputeBvhIfHwAvailable )
{
  if ( !_Initialized || !_Device )
    return false;

  _InstanceExactComputeBlas.clear();
  _HasExactHwSkinnedBlas = false;

  const bool hasHw = _Device->GetFeatures()._HasAccelerationStructure;
  const bool deferCompute = iDeferComputeBvhIfHwAvailable && hasHw;

  if ( deferCompute )
  {
    _ComputeBlasDirty = true;
    _MeshBlasRanges.resize(iScene.GetCpuMeshHeaders().size());
  }
  else
  {
    if ( !BuildComputeBlas(iScene) || !BuildComputeTlas(iScene) )
    {
      if ( oError )
        *oError = "GpuAccelStruct::Build failed while building Compute BVH.";
      return false;
    }
    _ComputeBlasDirty = false;
  }

  if ( hasHw )
  {
    if ( !BuildHwBlas(iScene, oError) || !BuildHwTlas(iScene, oError) )
      return false;
  }

  if ( _SkinnedAccelMode == SkinnedAccelMode::ExactPosedBlas )
    return BuildExactSkinnedBlas(iScene, oError);

  RefreshComputeAddresses();
  return true;
}

bool GpuAccelStruct::UpdateTlas( const GpuScene & iScene, std::string * oError )
{
  if ( !_Initialized || !_Device )
    return false;

  if ( _MeshBlasRanges.size() != iScene.GetCpuMeshHeaders().size() )
    return Build(iScene, oError, _ComputeBlasDirty);

  if ( !_ComputeBlasDirty )
  {
    if ( !BuildComputeTlas(iScene) )
    {
      if ( oError )
        *oError = "GpuAccelStruct::UpdateTlas failed while updating Compute BVH TLAS.";
      return false;
    }
  }

  if ( _Device->GetFeatures()._HasAccelerationStructure )
  {
    if ( !BuildHwTlas(iScene, oError) )
      return false;
  }

  RefreshComputeAddresses();
  return true;
}

bool GpuAccelStruct::BuildExactComputeSkinnedBlas( const GpuScene & iScene ) const
{
  const auto & headers   = iScene.GetCpuMeshHeaders();
  const auto & instances = iScene.GetCpuInstances();
  const auto & indices   = iScene.GetCpuIndices();

  if ( !BuildComputeBlas(iScene) )
    return false;

  _InstanceExactComputeBlas.assign(instances.size(), BlasRange{});
  const Gpu::BufferHandle megaVertBuf = iScene.GetVertexBuffer();

  for ( size_t instIdx = 0u; instIdx < instances.size(); ++instIdx )
  {
    const GpuInstanceData & inst = instances[instIdx];
    const bool isSkinned = ( ( inst._Flags & 2u ) != 0u );
    if ( ( inst._Visible == 0u ) || !isSkinned || ( inst._MeshIndex >= headers.size() ) )
      continue;

    const GpuMeshHeader & h = headers[inst._MeshIndex];
    const uint32_t triCount = h._IndexCount / 3u;
    if ( ( triCount == 0u ) || ( h._VertexCount == 0u ) || !megaVertBuf.IsValid() )
      continue;

    std::vector<GpuVertex> posedVerts(h._VertexCount);
    if ( !_Device->ReadbackBuffer(
           megaVertBuf,
           posedVerts.data(),
           static_cast<size_t>(h._VertexCount) * sizeof(GpuVertex),
           static_cast<size_t>(inst._VertexOffset) * sizeof(GpuVertex)) )
    {
      continue;
    }

    std::vector<PrimBounds> prims(triCount);
    Vec3 meshMin( std::numeric_limits<float>::max());
    Vec3 meshMax(-std::numeric_limits<float>::max());

    for ( uint32_t t = 0u; t < triCount; ++t )
    {
      const uint32_t i0 = indices[h._IndexOffset + t * 3u + 0u];
      const uint32_t i1 = indices[h._IndexOffset + t * 3u + 1u];
      const uint32_t i2 = indices[h._IndexOffset + t * 3u + 2u];

      const GpuVertex & gv0 = posedVerts[std::min(i0, h._VertexCount - 1u)];
      const GpuVertex & gv1 = posedVerts[std::min(i1, h._VertexCount - 1u)];
      const GpuVertex & gv2 = posedVerts[std::min(i2, h._VertexCount - 1u)];

      const Vec3 v0(gv0._PosX, gv0._PosY, gv0._PosZ);
      const Vec3 v1(gv1._PosX, gv1._PosY, gv1._PosZ);
      const Vec3 v2(gv2._PosX, gv2._PosY, gv2._PosZ);

      prims[t]._Min      = MinVec3(MinVec3(v0, v1), v2);
      prims[t]._Max      = MaxVec3(MaxVec3(v0, v1), v2);
      prims[t]._Centroid = ( v0 + v1 + v2 ) * ( 1.0f / 3.0f );

      meshMin = MinVec3(meshMin, prims[t]._Min);
      meshMax = MaxVec3(meshMax, prims[t]._Max);
    }

    std::vector<uint32_t> localTriIndices(triCount);
    std::iota(localTriIndices.begin(), localTriIndices.end(), 0u);

    std::vector<GpuBvhNode> localNodes;
    localNodes.reserve(triCount * 2u);
    localNodes.emplace_back();
    BuildBvhRecursive(0u, 0u, triCount, prims, localTriIndices, localNodes);

    const uint32_t nodeOffset = static_cast<uint32_t>(_CpuBlasNodes.size());
    const uint32_t triOffset  = static_cast<uint32_t>(_CpuBlasTriIndices.size());
    for ( GpuBvhNode & n : localNodes )
    {
      if ( n._Count > 0u )
        n._LeftFirst += triOffset;
      else
        n._LeftFirst += nodeOffset;
    }

    _CpuBlasNodes.insert(_CpuBlasNodes.end(), localNodes.begin(), localNodes.end());
    _CpuBlasTriIndices.insert(_CpuBlasTriIndices.end(), localTriIndices.begin(), localTriIndices.end());

    BlasRange & range   = _InstanceExactComputeBlas[instIdx];
    range._NodeOffset   = nodeOffset;
    range._TriOffset    = triOffset;
    range._VertexOffset = inst._VertexOffset;
    range._LocalMin     = meshMin;
    range._LocalMax     = meshMax;
    range._Valid        = true;
  }

  if ( !_CpuBlasNodes.empty() )
    UploadStorageBuffer(_BlasNodesBuffer, _CpuBlasNodes.data(), _CpuBlasNodes.size() * sizeof(GpuBvhNode));
  if ( !_CpuBlasTriIndices.empty() )
    UploadStorageBuffer(_BlasTriIndicesBuffer, _CpuBlasTriIndices.data(), _CpuBlasTriIndices.size() * sizeof(uint32_t));

  return BuildComputeTlas(iScene);
}

bool GpuAccelStruct::BuildExactSkinnedBlas( const GpuScene & iScene, std::string * oError )
{
  if ( !_Initialized || !_Device )
    return false;

  const auto & headers   = iScene.GetCpuMeshHeaders();
  const auto & instances = iScene.GetCpuInstances();
  if ( headers.empty() || instances.empty() )
    return true;

  const bool hasHw = _Device->GetFeatures()._HasAccelerationStructure;
  if ( _MeshBlasRanges.size() != headers.size() )
  {
    if ( !Build(iScene, oError, _ComputeBlasDirty && hasHw) )
      return false;
  }

  _Device->WaitIdle();

  // 1. Update Compute BVH immediately only when not deferred behind Hardware RT
  if ( !( _ComputeBlasDirty && hasHw ) )
  {
    if ( !BuildExactComputeSkinnedBlas(iScene) )
      return false;
    _ComputeBlasDirty = false;
  }
  else
  {
    _InstanceExactComputeBlas.clear();
  }

  // 2. Build exact per-skinned-instance Hardware RT BLASes directly on GPU from inst._VertexOffset
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( hasHw && _Hw )
  {
    VkDevice vkDev = _Device->GetImpl()->_Device;
    if ( _Hw->_InstanceExactBlasSlot.size() != instances.size() )
    {
      while ( _Hw->_BlasEntries.size() > headers.size() )
      {
        HwImpl::HwBlasEntry & entry = _Hw->_BlasEntries.back();
        if ( entry._Handle != VK_NULL_HANDLE )
          vkDestroyAccelerationStructureKHR(vkDev, entry._Handle, nullptr);
        if ( entry._Buffer.IsValid() )
          _Device->DestroyBuffer(entry._Buffer);
        _Hw->_BlasEntries.pop_back();
      }
      _Hw->_InstanceExactBlasSlot.assign(instances.size(), UINT32_MAX);
    }
    _HasExactHwSkinnedBlas = false;

    const GpuSceneAddresses & addr = iScene.GetAddresses();
    for ( size_t instIdx = 0u; instIdx < instances.size(); ++instIdx )
    {
      const GpuInstanceData & inst = instances[instIdx];
      const bool isSkinned = ( ( inst._Flags & 2u ) != 0u );
      if ( ( inst._Visible == 0u ) || !isSkinned || ( inst._MeshIndex >= headers.size() ) )
        continue;

      const GpuMeshHeader & h = headers[inst._MeshIndex];
      const uint32_t triCount = h._IndexCount / 3u;
      if ( ( triCount == 0u ) || ( h._VertexCount == 0u ) )
        continue;

      VkAccelerationStructureGeometryTrianglesDataKHR triData = {};
      triData.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
      triData.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
      triData.vertexData.deviceAddress = addr._VerticesAddr + static_cast<uint64_t>(inst._VertexOffset) * sizeof(GpuVertex);
      triData.vertexStride = sizeof(GpuVertex);
      triData.maxVertex = h._VertexCount - 1u;
      triData.indexType = VK_INDEX_TYPE_UINT32;
      triData.indexData.deviceAddress = addr._IndicesAddr + static_cast<uint64_t>(h._IndexOffset) * sizeof(uint32_t);

      VkAccelerationStructureGeometryKHR geom = {};
      geom.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
      geom.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
      geom.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
      geom.geometry.triangles = triData;

      VkAccelerationStructureBuildGeometryInfoKHR buildInfo = {};
      buildInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
      buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
      buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
      buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
      buildInfo.geometryCount = 1u;
      buildInfo.pGeometries = &geom;

      VkAccelerationStructureBuildSizesInfoKHR sizeInfo = {};
      sizeInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
      vkGetAccelerationStructureBuildSizesKHR(
        vkDev,
        VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
        &buildInfo,
        &triCount,
        &sizeInfo);

      uint32_t slot = _Hw->_InstanceExactBlasSlot[instIdx];
      VkAccelerationStructureKHR blasHandle = VK_NULL_HANDLE;
      bool reuseSlot = false;
      if ( ( slot != UINT32_MAX ) && ( slot < _Hw->_BlasEntries.size() ) )
      {
        const Gpu::GpuBufferRecord * existingRec = _Device->GetImpl()->_Buffers.TryGet(_Hw->_BlasEntries[slot]._Buffer);
        if ( existingRec && ( existingRec->_Size >= sizeInfo.accelerationStructureSize ) && ( _Hw->_BlasEntries[slot]._Handle != VK_NULL_HANDLE ) )
        {
          blasHandle = _Hw->_BlasEntries[slot]._Handle;
          reuseSlot  = true;
        }
      }

      Gpu::BufferHandle asBuf;
      if ( !reuseSlot )
      {
        Gpu::BufferDesc asBufDesc;
        asBufDesc._Size        = sizeInfo.accelerationStructureSize;
        asBufDesc._Usage       = Gpu::BufferUsage::AccelStructStorage | Gpu::BufferUsage::ShaderDeviceAddress;
        asBufDesc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
        asBuf = _Device->CreateBuffer(asBufDesc);
        if ( !asBuf.IsValid() )
          continue;

        const Gpu::GpuBufferRecord * asBufRec = _Device->GetImpl()->_Buffers.TryGet(asBuf);
        VkAccelerationStructureCreateInfoKHR asCI = {};
        asCI.sType  = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
        asCI.buffer = asBufRec->_Buffer;
        asCI.size   = sizeInfo.accelerationStructureSize;
        asCI.type   = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;

        if ( vkCreateAccelerationStructureKHR(vkDev, &asCI, nullptr, &blasHandle) != VK_SUCCESS )
        {
          _Device->DestroyBuffer(asBuf);
          continue;
        }
      }

      Gpu::BufferDesc scratchDesc;
      scratchDesc._Size        = std::max<uint64_t>(sizeInfo.buildScratchSize, 256u);
      scratchDesc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress;
      scratchDesc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
      Gpu::BufferHandle scratchBuf = _Device->CreateBuffer(scratchDesc);
      if ( !scratchBuf.IsValid() )
      {
        if ( !reuseSlot )
        {
          vkDestroyAccelerationStructureKHR(vkDev, blasHandle, nullptr);
          _Device->DestroyBuffer(asBuf);
        }
        continue;
      }

      buildInfo.dstAccelerationStructure  = blasHandle;
      buildInfo.scratchData.deviceAddress = _Device->GetBufferDeviceAddress(scratchBuf);

      VkAccelerationStructureBuildRangeInfoKHR rangeInfo = {};
      rangeInfo.primitiveCount = triCount;
      const VkAccelerationStructureBuildRangeInfoKHR * pRange = &rangeInfo;

      const bool ok = _Device->ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
        VkCommandBuffer vkCmd = static_cast<VkCommandBuffer>(ioCmd.GetNativeHandle());
        vkCmdBuildAccelerationStructuresKHR(vkCmd, 1u, &buildInfo, &pRange);
      });
      _Device->DestroyBuffer(scratchBuf);

      if ( !ok )
      {
        if ( !reuseSlot )
        {
          vkDestroyAccelerationStructureKHR(vkDev, blasHandle, nullptr);
          _Device->DestroyBuffer(asBuf);
        }
        continue;
      }

      if ( !reuseSlot )
      {
        VkAccelerationStructureDeviceAddressInfoKHR addrInfo = {};
        addrInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
        addrInfo.accelerationStructure = blasHandle;

        const uint32_t newSlot = static_cast<uint32_t>(_Hw->_BlasEntries.size());
        HwImpl::HwBlasEntry entry;
        entry._Handle        = blasHandle;
        entry._Buffer        = asBuf;
        entry._DeviceAddress = vkGetAccelerationStructureDeviceAddressKHR(vkDev, &addrInfo);
        _Hw->_BlasEntries.push_back(entry);
        _Hw->_InstanceExactBlasSlot[instIdx] = newSlot;
      }
      _HasExactHwSkinnedBlas = true;
    }

    if ( !BuildHwTlas(iScene, oError) )
      return false;
  }
#endif

  RefreshComputeAddresses();
  return true;
}

bool GpuAccelStruct::EnsureComputeBvh( const GpuScene & iScene ) const
{
  if ( !_Initialized || !_Device )
    return false;

  if ( !_ComputeBlasDirty )
    return true;

  if ( _SkinnedAccelMode == SkinnedAccelMode::ExactPosedBlas )
  {
    if ( !BuildExactComputeSkinnedBlas(iScene) )
      return false;
  }
  else
  {
    if ( !BuildComputeBlas(iScene) || !BuildComputeTlas(iScene) )
      return false;
  }

  _ComputeBlasDirty = false;
  RefreshComputeAddresses();
  return true;
}

// ----------------------------------------------------------------------------
// Compute BVH (Permanent Vulkan 1.3 Compute Fallback)
// ----------------------------------------------------------------------------

bool GpuAccelStruct::BuildComputeBlas( const GpuScene & iScene ) const
{
  const auto & headers  = iScene.GetCpuMeshHeaders();
  const auto & vertices = iScene.GetCpuVertices();
  const auto & indices  = iScene.GetCpuIndices();

  _MeshBlasRanges.clear();
  _CpuBlasNodes.clear();
  _CpuBlasTriIndices.clear();
  _MeshBlasRanges.resize(headers.size());

  for ( size_t m = 0; m < headers.size(); ++m )
  {
    const GpuMeshHeader & h = headers[m];
    const uint32_t triCount = h._IndexCount / 3u;
    if ( triCount == 0u )
      continue;

    std::vector<PrimBounds> prims(triCount);
    Vec3 meshMin( std::numeric_limits<float>::max());
    Vec3 meshMax(-std::numeric_limits<float>::max());

    for ( uint32_t t = 0u; t < triCount; ++t )
    {
      const uint32_t i0 = indices[h._IndexOffset + t * 3u + 0u];
      const uint32_t i1 = indices[h._IndexOffset + t * 3u + 1u];
      const uint32_t i2 = indices[h._IndexOffset + t * 3u + 2u];

      const GpuVertex & gv0 = vertices[h._VertexOffset + i0];
      const GpuVertex & gv1 = vertices[h._VertexOffset + i1];
      const GpuVertex & gv2 = vertices[h._VertexOffset + i2];

      const Vec3 v0(gv0._PosX, gv0._PosY, gv0._PosZ);
      const Vec3 v1(gv1._PosX, gv1._PosY, gv1._PosZ);
      const Vec3 v2(gv2._PosX, gv2._PosY, gv2._PosZ);

      prims[t]._Min      = MinVec3(MinVec3(v0, v1), v2);
      prims[t]._Max      = MaxVec3(MaxVec3(v0, v1), v2);
      prims[t]._Centroid = (v0 + v1 + v2) * (1.0f / 3.0f);

      meshMin = MinVec3(meshMin, prims[t]._Min);
      meshMax = MaxVec3(meshMax, prims[t]._Max);
    }

    std::vector<uint32_t> localTriIndices(triCount);
    std::iota(localTriIndices.begin(), localTriIndices.end(), 0u);

    std::vector<GpuBvhNode> localNodes;
    localNodes.reserve(triCount * 2u);
    localNodes.emplace_back();
    BuildBvhRecursive(0u, 0u, triCount, prims, localTriIndices, localNodes);

    const uint32_t nodeOffset = static_cast<uint32_t>(_CpuBlasNodes.size());
    const uint32_t triOffset  = static_cast<uint32_t>(_CpuBlasTriIndices.size());

    // Patch local node child / triangle offsets into global mega-BVH buffers
    for ( GpuBvhNode & n : localNodes )
    {
      if ( n._Count > 0u )
        n._LeftFirst += triOffset;
      else
        n._LeftFirst += nodeOffset;
    }

    _CpuBlasNodes.insert(_CpuBlasNodes.end(), localNodes.begin(), localNodes.end());
    _CpuBlasTriIndices.insert(_CpuBlasTriIndices.end(), localTriIndices.begin(), localTriIndices.end());

    _MeshBlasRanges[m]._NodeOffset   = nodeOffset;
    _MeshBlasRanges[m]._TriOffset    = triOffset;
    _MeshBlasRanges[m]._VertexOffset = h._VertexOffset;
    _MeshBlasRanges[m]._LocalMin     = meshMin;
    _MeshBlasRanges[m]._LocalMax     = meshMax;
    _MeshBlasRanges[m]._Valid        = true;
  }

  if ( !_CpuBlasNodes.empty() )
    UploadStorageBuffer(_BlasNodesBuffer, _CpuBlasNodes.data(), _CpuBlasNodes.size() * sizeof(GpuBvhNode));
  if ( !_CpuBlasTriIndices.empty() )
    UploadStorageBuffer(_BlasTriIndicesBuffer, _CpuBlasTriIndices.data(), _CpuBlasTriIndices.size() * sizeof(uint32_t));

  return true;
}

bool GpuAccelStruct::BuildComputeTlas( const GpuScene & iScene ) const
{
  const auto & instances = iScene.GetCpuInstances();
  const auto & headers   = iScene.GetCpuMeshHeaders();

  _CpuBvhInstances.clear();
  _CpuTlasNodes.clear();
  _CpuTlasInstIndices.clear();

  std::vector<PrimBounds> instBounds;
  instBounds.reserve(instances.size());

  for ( uint32_t i = 0u; i < static_cast<uint32_t>(instances.size()); ++i )
  {
    const GpuInstanceData & inst = instances[i];
    if ( ( inst._Visible == 0u ) || ( inst._IndexCount == 0u ) || ( inst._MeshIndex >= _MeshBlasRanges.size() ) )
      continue;

    const bool hasExactInstBlas = ( i < _InstanceExactComputeBlas.size() ) && _InstanceExactComputeBlas[i]._Valid;
    const BlasRange & blas = hasExactInstBlas
      ? _InstanceExactComputeBlas[i]
      : _MeshBlasRanges[inst._MeshIndex];

    const bool isSkinned = ( ( inst._Flags & 2u ) != 0u );
    const uint32_t effectiveVertexOffset = hasExactInstBlas
      ? blas._VertexOffset
      : ( ( isSkinned && ( inst._MeshIndex < headers.size() ) )
          ? headers[inst._MeshIndex]._VertexOffset
          : inst._VertexOffset );

    Vec3 wMin, wMax;
    TransformAabb(inst._WorldMatrix, blas._LocalMin, blas._LocalMax, wMin, wMax);

    PrimBounds pb;
    pb._Min      = wMin;
    pb._Max      = wMax;
    pb._Centroid = 0.5f * (wMin + wMax);
    instBounds.push_back(pb);

    GpuBvhInstance bvhInst;
    bvhInst._InvWorldMatrix = glm::inverse(inst._WorldMatrix);
    bvhInst._BlasNodeOffset = blas._NodeOffset;
    bvhInst._BlasTriOffset  = blas._TriOffset;
    bvhInst._VertexOffset   = effectiveVertexOffset;
    bvhInst._IndexOffset    = inst._IndexOffset;
    bvhInst._InstanceIndex  = i;
    bvhInst._Mask           = inst._RayTraceMask;
    _CpuBvhInstances.push_back(bvhInst);
  }

  if ( !_CpuBvhInstances.empty() )
  {
    const uint32_t count = static_cast<uint32_t>(_CpuBvhInstances.size());
    _CpuTlasInstIndices.resize(count);
    std::iota(_CpuTlasInstIndices.begin(), _CpuTlasInstIndices.end(), 0u);

    _CpuTlasNodes.reserve(count * 2u);
    _CpuTlasNodes.emplace_back();
    BuildBvhRecursive(0u, 0u, count, instBounds, _CpuTlasInstIndices, _CpuTlasNodes);

    UploadStorageBuffer(_TlasNodesBuffer, _CpuTlasNodes.data(), _CpuTlasNodes.size() * sizeof(GpuBvhNode));
    UploadStorageBuffer(_TlasInstIndicesBuffer, _CpuTlasInstIndices.data(), _CpuTlasInstIndices.size() * sizeof(uint32_t));
    UploadStorageBuffer(_BvhInstancesBuffer, _CpuBvhInstances.data(), _CpuBvhInstances.size() * sizeof(GpuBvhInstance));
  }

  return true;
}

// ----------------------------------------------------------------------------
// Hardware RT BLAS & TLAS (VK_KHR_acceleration_structure)
// ----------------------------------------------------------------------------

bool GpuAccelStruct::BuildHwBlas( const GpuScene & iScene, std::string * oError )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  _Device->WaitIdle();
  _Hw->DestroyBlas(*_Device);

  const auto & headers = iScene.GetCpuMeshHeaders();
  const GpuSceneAddresses & addr = iScene.GetAddresses();
  if ( headers.empty() || ( addr._VerticesAddr == 0u ) || ( addr._IndicesAddr == 0u ) )
    return true;

  VkDevice vkDev = _Device->GetImpl()->_Device;
  _Hw->_BlasEntries.resize(headers.size());

  struct PendingBlasBuild
  {
    size_t                                      _MeshIdx     = 0u;
    uint32_t                                    _TriCount    = 0u;
    uint64_t                                    _ScratchSize = 0u;
    VkAccelerationStructureGeometryKHR          _Geom        = {};
    VkAccelerationStructureBuildGeometryInfoKHR _BuildInfo   = {};
    VkAccelerationStructureBuildRangeInfoKHR    _RangeInfo   = {};
  };

  std::vector<PendingBlasBuild> pending;
  pending.reserve(headers.size());

  constexpr uint64_t kScratchAlignment = 256u;
  auto alignUp = []( uint64_t iVal, uint64_t iAlign ) -> uint64_t {
    return (iVal + iAlign - 1u) & ~(iAlign - 1u);
  };

  for ( size_t m = 0; m < headers.size(); ++m )
  {
    const GpuMeshHeader & h = headers[m];
    const uint32_t triCount = h._IndexCount / 3u;
    if ( ( triCount == 0u ) || ( h._VertexCount == 0u ) )
      continue;

    PendingBlasBuild item;
    item._MeshIdx  = m;
    item._TriCount = triCount;

    VkAccelerationStructureGeometryTrianglesDataKHR triData = {};
    triData.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
    triData.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    triData.vertexData.deviceAddress = addr._VerticesAddr + static_cast<uint64_t>(h._VertexOffset) * sizeof(GpuVertex);
    triData.vertexStride = sizeof(GpuVertex);
    triData.maxVertex = h._VertexCount - 1u;
    triData.indexType = VK_INDEX_TYPE_UINT32;
    triData.indexData.deviceAddress = addr._IndicesAddr + static_cast<uint64_t>(h._IndexOffset) * sizeof(uint32_t);

    item._Geom.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    item._Geom.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    item._Geom.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
    item._Geom.geometry.triangles = triData;

    item._BuildInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    item._BuildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    item._BuildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR
      | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
    item._BuildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    item._BuildInfo.geometryCount = 1u;
    item._BuildInfo.pGeometries = &item._Geom;

    VkAccelerationStructureBuildSizesInfoKHR sizeInfo = {};
    sizeInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    vkGetAccelerationStructureBuildSizesKHR(
      vkDev,
      VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
      &item._BuildInfo,
      &triCount,
      &sizeInfo);

    Gpu::BufferDesc asBufDesc;
    asBufDesc._Size        = sizeInfo.accelerationStructureSize;
    asBufDesc._Usage       = Gpu::BufferUsage::AccelStructStorage | Gpu::BufferUsage::ShaderDeviceAddress;
    asBufDesc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
    Gpu::BufferHandle asBuf = _Device->CreateBuffer(asBufDesc);
    if ( !asBuf.IsValid() )
    {
      if ( oError ) *oError = "GpuAccelStruct::BuildHwBlas: failed to allocate BLAS buffer.";
      return false;
    }

    const Gpu::GpuBufferRecord * asBufRec = _Device->GetImpl()->_Buffers.TryGet(asBuf);
    VkAccelerationStructureCreateInfoKHR asCI = {};
    asCI.sType  = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    asCI.buffer = asBufRec->_Buffer;
    asCI.size   = sizeInfo.accelerationStructureSize;
    asCI.type   = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;

    VkAccelerationStructureKHR blasHandle = VK_NULL_HANDLE;
    if ( vkCreateAccelerationStructureKHR(vkDev, &asCI, nullptr, &blasHandle) != VK_SUCCESS )
    {
      _Device->DestroyBuffer(asBuf);
      if ( oError ) *oError = "GpuAccelStruct::BuildHwBlas: vkCreateAccelerationStructureKHR failed.";
      return false;
    }

    VkAccelerationStructureDeviceAddressInfoKHR addrInfo = {};
    addrInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
    addrInfo.accelerationStructure = blasHandle;

    _Hw->_BlasEntries[m]._Handle        = blasHandle;
    _Hw->_BlasEntries[m]._Buffer        = asBuf;
    _Hw->_BlasEntries[m]._DeviceAddress = vkGetAccelerationStructureDeviceAddressKHR(vkDev, &addrInfo);

    item._BuildInfo.dstAccelerationStructure = blasHandle;
    item._RangeInfo.primitiveCount           = triCount;
    item._ScratchSize                        = alignUp(std::max<uint64_t>(sizeInfo.buildScratchSize, kScratchAlignment), kScratchAlignment);
    pending.push_back(item);
  }

  if ( pending.empty() )
    return true;

  // Execute BLAS builds in batched submissions (up to 64 MB shared scratch buffer per batch)
  constexpr uint64_t kMaxBatchScratchBytes = 64ull * 1024ull * 1024ull;
  size_t cursor = 0u;
  while ( cursor < pending.size() )
  {
    size_t batchEnd = cursor;
    uint64_t batchScratchBytes = 0u;
    while ( batchEnd < pending.size() )
    {
      const uint64_t needed = pending[batchEnd]._ScratchSize;
      if ( ( batchEnd > cursor ) && ( batchScratchBytes + needed > kMaxBatchScratchBytes ) )
        break;
      batchScratchBytes += needed;
      ++batchEnd;
    }

    Gpu::BufferDesc scratchDesc;
    scratchDesc._Size        = std::max<uint64_t>(batchScratchBytes, kScratchAlignment);
    scratchDesc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress;
    scratchDesc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
    Gpu::BufferHandle scratchBuf = _Device->CreateBuffer(scratchDesc);
    if ( !scratchBuf.IsValid() )
    {
      if ( oError ) *oError = "GpuAccelStruct::BuildHwBlas: failed to allocate BLAS scratch buffer.";
      return false;
    }

    const uint64_t baseScratchAddr = _Device->GetBufferDeviceAddress(scratchBuf);
    const size_t batchCount = batchEnd - cursor;

    std::vector<VkAccelerationStructureBuildGeometryInfoKHR> buildInfos(batchCount);
    std::vector<const VkAccelerationStructureBuildRangeInfoKHR *> rangePtrs(batchCount);

    uint64_t runningOffset = 0u;
    for ( size_t i = 0u; i < batchCount; ++i )
    {
      PendingBlasBuild & item = pending[cursor + i];
      item._BuildInfo.pGeometries               = &item._Geom;
      item._BuildInfo.scratchData.deviceAddress = baseScratchAddr + runningOffset;
      runningOffset += item._ScratchSize;

      buildInfos[i] = item._BuildInfo;
      rangePtrs[i]  = &item._RangeInfo;
    }

    const bool ok = _Device->ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
      VkCommandBuffer vkCmd = static_cast<VkCommandBuffer>(ioCmd.GetNativeHandle());
      vkCmdBuildAccelerationStructuresKHR(
        vkCmd,
        static_cast<uint32_t>(batchCount),
        buildInfos.data(),
        rangePtrs.data());
    });

    _Device->DestroyBuffer(scratchBuf);
    if ( !ok )
    {
      if ( oError ) *oError = "GpuAccelStruct::BuildHwBlas: batched GPU BLAS build failed.";
      return false;
    }

    cursor = batchEnd;
  }

  return true;
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
  _Hw->DestroyBlas(*_Device);

  const auto & headers = iScene.GetCpuMeshHeaders();
  if ( headers.empty() )
    return true;

  Gpu::Device::Impl * devImpl = _Device->GetImpl();
  if ( !devImpl || !devImpl->_Device || !devImpl->_CommandQueue )
    return false;

  const Gpu::GpuBufferRecord * vertRec = devImpl->_Buffers.TryGet(iScene.GetVertexBuffer());
  const Gpu::GpuBufferRecord * idxRec  = devImpl->_Buffers.TryGet(iScene.GetIndexBuffer());
  if ( !vertRec || !idxRec || !vertRec->_Buffer || !idxRec->_Buffer )
    return true;

  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
  MTL::Device * mtlDev = devImpl->_Device;
  _Hw->_BlasEntries.assign(headers.size(), nullptr);

  struct PendingMtlBlas
  {
    size_t                                          _MeshIdx = 0u;
    MTL::PrimitiveAccelerationStructureDescriptor * _Desc    = nullptr;
    MTL::AccelerationStructure *                    _Blas    = nullptr;
    uint64_t                                        _Scratch = 0u;
  };

  std::vector<PendingMtlBlas> pending;
  pending.reserve(headers.size());
  uint64_t maxScratchSize = 0u;

  for ( size_t m = 0u; m < headers.size(); ++m )
  {
    const GpuMeshHeader & h = headers[m];
    const uint32_t triCount = h._IndexCount / 3u;
    if ( ( triCount == 0u ) || ( h._VertexCount == 0u ) )
      continue;

    MTL::AccelerationStructureTriangleGeometryDescriptor * triDesc =
      MTL::AccelerationStructureTriangleGeometryDescriptor::descriptor();
    triDesc->setVertexBuffer(vertRec->_Buffer);
    triDesc->setVertexBufferOffset(static_cast<NS::UInteger>(h._VertexOffset) * sizeof(GpuVertex));
    triDesc->setVertexStride(sizeof(GpuVertex));
    triDesc->setVertexFormat(MTL::AttributeFormatFloat3);
    triDesc->setIndexBuffer(idxRec->_Buffer);
    triDesc->setIndexBufferOffset(static_cast<NS::UInteger>(h._IndexOffset) * sizeof(uint32_t));
    triDesc->setIndexType(MTL::IndexTypeUInt32);
    triDesc->setTriangleCount(triCount);
    triDesc->setOpaque(true);

    NS::Object * geomArrObj = triDesc;
    NS::Array * geomArr = NS::Array::array(&geomArrObj, 1u);

    MTL::PrimitiveAccelerationStructureDescriptor * primDesc =
      MTL::PrimitiveAccelerationStructureDescriptor::descriptor();
    primDesc->setGeometryDescriptors(geomArr);

    const MTL::AccelerationStructureSizes sizes = mtlDev->accelerationStructureSizes(primDesc);
    MTL::AccelerationStructure * blas = mtlDev->newAccelerationStructure(sizes.accelerationStructureSize);
    if ( !blas )
    {
      pool->release();
      if ( oError ) *oError = "GpuAccelStruct::BuildHwBlas (Metal): newAccelerationStructure failed.";
      return false;
    }

    _Hw->_BlasEntries[m] = blas;
    maxScratchSize = std::max<uint64_t>(maxScratchSize, sizes.buildScratchBufferSize);
    pending.push_back({ m, primDesc, blas, sizes.buildScratchBufferSize });
  }

  if ( !pending.empty() )
  {
    MTL::Buffer * scratchBuf = mtlDev->newBuffer(
      static_cast<NS::UInteger>(std::max<uint64_t>(maxScratchSize, 256u)),
      MTL::ResourceStorageModePrivate);
    if ( !scratchBuf )
    {
      pool->release();
      if ( oError ) *oError = "GpuAccelStruct::BuildHwBlas (Metal): scratch buffer allocation failed.";
      return false;
    }

    MTL::CommandBuffer * cmdBuf = devImpl->_CommandQueue->commandBuffer();
    MTL::AccelerationStructureCommandEncoder * enc = cmdBuf ? cmdBuf->accelerationStructureCommandEncoder() : nullptr;
    if ( !enc )
    {
      scratchBuf->release();
      pool->release();
      if ( oError ) *oError = "GpuAccelStruct::BuildHwBlas (Metal): accelerationStructureCommandEncoder failed.";
      return false;
    }

    for ( const PendingMtlBlas & item : pending )
      enc->buildAccelerationStructure(item._Blas, item._Desc, scratchBuf, 0u);

    enc->endEncoding();
    cmdBuf->commit();
    cmdBuf->waitUntilCompleted();
    const bool ok = ( cmdBuf->status() == MTL::CommandBufferStatusCompleted );
    scratchBuf->release();

    if ( !ok )
    {
      pool->release();
      if ( oError ) *oError = "GpuAccelStruct::BuildHwBlas (Metal): GPU BLAS build failed.";
      return false;
    }
  }

  pool->release();
  return true;
#else
  (void)iScene; (void)oError;
  return true;
#endif
}

bool GpuAccelStruct::BuildHwTlas( const GpuScene & iScene, std::string * oError )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  const auto & instances = iScene.GetCpuInstances();
  std::vector<VkAccelerationStructureInstanceKHR> vkInstances;
  vkInstances.reserve(instances.size());

  for ( uint32_t i = 0u; i < static_cast<uint32_t>(instances.size()); ++i )
  {
    const GpuInstanceData & inst = instances[i];
    if ( inst._Visible == 0u )
      continue;

    uint32_t blasSlot = inst._MeshIndex;
    if ( ( i < _Hw->_InstanceExactBlasSlot.size() ) && ( _Hw->_InstanceExactBlasSlot[i] != UINT32_MAX ) )
      blasSlot = _Hw->_InstanceExactBlasSlot[i];
    if ( blasSlot >= _Hw->_BlasEntries.size() )
      continue;

    const uint64_t blasAddr = _Hw->_BlasEntries[blasSlot]._DeviceAddress;
    if ( blasAddr == 0u )
      continue;

    VkAccelerationStructureInstanceKHR vkInst = {};
    for ( int r = 0; r < 3; ++r )
    {
      for ( int c = 0; c < 4; ++c )
        vkInst.transform.matrix[r][c] = inst._WorldMatrix[c][r];
    }
    vkInst.instanceCustomIndex = i & 0x00FFFFFFu;
    vkInst.mask                = inst._RayTraceMask & 0xFFu;
    vkInst.instanceShaderBindingTableRecordOffset = 0u;
    vkInst.flags               = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
    vkInst.accelerationStructureReference = blasAddr;
    vkInstances.push_back(vkInst);
  }

  if ( vkInstances.empty() && ( _Hw->_TlasHandle == VK_NULL_HANDLE ) )
    return true;

  const uint32_t instCount = static_cast<uint32_t>(vkInstances.size());
  const uint64_t instBytes = std::max<uint64_t>(
    vkInstances.size() * sizeof(VkAccelerationStructureInstanceKHR),
    sizeof(VkAccelerationStructureInstanceKHR));

  // Persistent CpuToGpu TLAS instance buffer (grow with 2x headroom when needed)
  if ( !_Hw->_TlasInstanceBuffer.IsValid() || ( _Hw->_TlasInstanceCapacityBytes < instBytes ) )
  {
    if ( _Hw->_TlasInstanceBuffer.IsValid() )
      _Device->DestroyBuffer(_Hw->_TlasInstanceBuffer);

    const uint64_t newCap = std::max<uint64_t>(instBytes * 2u, 64u * sizeof(VkAccelerationStructureInstanceKHR));
    Gpu::BufferDesc instBufDesc;
    instBufDesc._Size        = newCap;
    instBufDesc._Usage       = Gpu::BufferUsage::AccelStructInput | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferDst;
    instBufDesc._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
    _Hw->_TlasInstanceBuffer = _Device->CreateBuffer(instBufDesc);
    if ( !_Hw->_TlasInstanceBuffer.IsValid() )
    {
      _Hw->_TlasInstanceCapacityBytes = 0u;
      if ( oError ) *oError = "GpuAccelStruct::BuildHwTlas: failed to create persistent instance buffer.";
      return false;
    }
    _Hw->_TlasInstanceCapacityBytes = newCap;
  }

  if ( !vkInstances.empty() )
    _Device->UploadBuffer(_Hw->_TlasInstanceBuffer, vkInstances.data(), vkInstances.size() * sizeof(VkAccelerationStructureInstanceKHR));

  VkAccelerationStructureGeometryInstancesDataKHR instData = {};
  instData.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
  instData.arrayOfPointers = VK_FALSE;
  instData.data.deviceAddress = _Device->GetBufferDeviceAddress(_Hw->_TlasInstanceBuffer);

  VkAccelerationStructureGeometryKHR geom = {};
  geom.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
  geom.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
  geom.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
  geom.geometry.instances = instData;

  VkAccelerationStructureBuildGeometryInfoKHR buildInfo = {};
  buildInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
  buildInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
  buildInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
  buildInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
  buildInfo.geometryCount = 1u;
  buildInfo.pGeometries = &geom;

  VkDevice vkDev = _Device->GetImpl()->_Device;
  const uint32_t maxCapacityInstances = std::max<uint32_t>(
    instCount,
    static_cast<uint32_t>(_Hw->_TlasInstanceCapacityBytes / sizeof(VkAccelerationStructureInstanceKHR)));

  VkAccelerationStructureBuildSizesInfoKHR sizeInfo = {};
  sizeInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
  vkGetAccelerationStructureBuildSizesKHR(
    vkDev,
    VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
    &buildInfo,
    &instCount,
    &sizeInfo);

  // Only reallocate TLAS handle/buffer + update bindless descriptor when capacity is exceeded
  if ( ( _Hw->_TlasHandle == VK_NULL_HANDLE )
    || !_Hw->_TlasBuffer.IsValid()
    || ( sizeInfo.accelerationStructureSize > _Hw->_TlasBufferCapacityBytes ) )
  {
    _Device->WaitIdle();

    if ( _Hw->_TlasHandle != VK_NULL_HANDLE )
    {
      vkDestroyAccelerationStructureKHR(vkDev, _Hw->_TlasHandle, nullptr);
      _Hw->_TlasHandle = VK_NULL_HANDLE;
    }
    if ( _Hw->_TlasBuffer.IsValid() )
    {
      _Device->DestroyBuffer(_Hw->_TlasBuffer);
      _Hw->_TlasBuffer = Gpu::BufferHandle::Invalid();
    }

    VkAccelerationStructureBuildSizesInfoKHR capSizeInfo = {};
    capSizeInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    vkGetAccelerationStructureBuildSizesKHR(
      vkDev,
      VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
      &buildInfo,
      &maxCapacityInstances,
      &capSizeInfo);

    const uint64_t allocSize = std::max<uint64_t>(
      std::max<uint64_t>(sizeInfo.accelerationStructureSize, capSizeInfo.accelerationStructureSize),
      65536u);

    Gpu::BufferDesc tlasBufDesc;
    tlasBufDesc._Size        = allocSize;
    tlasBufDesc._Usage       = Gpu::BufferUsage::AccelStructStorage | Gpu::BufferUsage::ShaderDeviceAddress;
    tlasBufDesc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
    _Hw->_TlasBuffer = _Device->CreateBuffer(tlasBufDesc);
    if ( !_Hw->_TlasBuffer.IsValid() )
    {
      _Hw->_TlasBufferCapacityBytes = 0u;
      if ( oError ) *oError = "GpuAccelStruct::BuildHwTlas: failed to create TLAS storage buffer.";
      return false;
    }
    _Hw->_TlasBufferCapacityBytes = allocSize;

    const Gpu::GpuBufferRecord * tlasBufRec = _Device->GetImpl()->_Buffers.TryGet(_Hw->_TlasBuffer);
    VkAccelerationStructureCreateInfoKHR asCI = {};
    asCI.sType  = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    asCI.buffer = tlasBufRec->_Buffer;
    asCI.size   = allocSize;
    asCI.type   = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;

    if ( vkCreateAccelerationStructureKHR(vkDev, &asCI, nullptr, &_Hw->_TlasHandle) != VK_SUCCESS )
    {
      _Device->DestroyBuffer(_Hw->_TlasBuffer);
      _Hw->_TlasBuffer = Gpu::BufferHandle::Invalid();
      _Hw->_TlasBufferCapacityBytes = 0u;
      if ( oError ) *oError = "GpuAccelStruct::BuildHwTlas: vkCreateAccelerationStructureKHR failed.";
      return false;
    }

    VkAccelerationStructureDeviceAddressInfoKHR addrInfo = {};
    addrInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
    addrInfo.accelerationStructure = _Hw->_TlasHandle;
    _Hw->_TlasDeviceAddress = vkGetAccelerationStructureDeviceAddressKHR(vkDev, &addrInfo);

    // Update global bindless Set 0, Binding 2 only when _TlasHandle changes
    _Device->GetImpl()->UpdateBindlessTlas(_Hw->_TlasHandle);
  }

  // Persistent TLAS scratch buffer
  const uint64_t neededScratch = std::max<uint64_t>(sizeInfo.buildScratchSize, 256u);
  if ( !_Hw->_TlasScratchBuffer.IsValid() || ( _Hw->_TlasScratchCapacityBytes < neededScratch ) )
  {
    if ( _Hw->_TlasScratchBuffer.IsValid() )
      _Device->DestroyBuffer(_Hw->_TlasScratchBuffer);

    const uint64_t newScratchCap = std::max<uint64_t>(neededScratch * 2u, 65536u);
    Gpu::BufferDesc scratchDesc;
    scratchDesc._Size        = newScratchCap;
    scratchDesc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress;
    scratchDesc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
    _Hw->_TlasScratchBuffer = _Device->CreateBuffer(scratchDesc);
    if ( !_Hw->_TlasScratchBuffer.IsValid() )
    {
      _Hw->_TlasScratchCapacityBytes = 0u;
      if ( oError ) *oError = "GpuAccelStruct::BuildHwTlas: failed to create TLAS scratch buffer.";
      return false;
    }
    _Hw->_TlasScratchCapacityBytes = newScratchCap;
  }

  buildInfo.dstAccelerationStructure  = _Hw->_TlasHandle;
  buildInfo.scratchData.deviceAddress = _Device->GetBufferDeviceAddress(_Hw->_TlasScratchBuffer);

  VkAccelerationStructureBuildRangeInfoKHR rangeInfo = {};
  rangeInfo.primitiveCount = instCount;
  const VkAccelerationStructureBuildRangeInfoKHR * pRange = &rangeInfo;

  const bool ok = _Device->ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
    VkCommandBuffer vkCmd = static_cast<VkCommandBuffer>(ioCmd.GetNativeHandle());

    VkMemoryBarrier2 preBarrier = {};
    preBarrier.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    preBarrier.srcStageMask  = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
                             | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT
                             | VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
    preBarrier.srcAccessMask = VK_ACCESS_2_SHADER_READ_BIT
                             | VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR
                             | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    preBarrier.dstStageMask  = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
    preBarrier.dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR
                             | VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR;

    VkDependencyInfo preDep = {};
    preDep.sType              = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    preDep.memoryBarrierCount = 1u;
    preDep.pMemoryBarriers    = &preBarrier;
    vkCmdPipelineBarrier2(vkCmd, &preDep);

    vkCmdBuildAccelerationStructuresKHR(vkCmd, 1u, &buildInfo, &pRange);

    VkMemoryBarrier2 postBarrier = {};
    postBarrier.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    postBarrier.srcStageMask  = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
    postBarrier.srcAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    postBarrier.dstStageMask  = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
                              | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    postBarrier.dstAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR
                              | VK_ACCESS_2_SHADER_READ_BIT;

    VkDependencyInfo postDep = {};
    postDep.sType              = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    postDep.memoryBarrierCount = 1u;
    postDep.pMemoryBarriers    = &postBarrier;
    vkCmdPipelineBarrier2(vkCmd, &postDep);
  });

  if ( !ok )
  {
    if ( oError ) *oError = "GpuAccelStruct::BuildHwTlas: GPU TLAS build failed.";
    return false;
  }

  return true;
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
  Gpu::Device::Impl * devImpl = _Device->GetImpl();
  if ( !devImpl || !devImpl->_Device || !devImpl->_CommandQueue )
    return false;

  const auto & instances = iScene.GetCpuInstances();

  std::vector<MTL::AccelerationStructure *> validBlases;
  std::vector<uint32_t> meshToCompact(_Hw->_BlasEntries.size(), UINT32_MAX);
  validBlases.reserve(_Hw->_BlasEntries.size());
  for ( size_t m = 0u; m < _Hw->_BlasEntries.size(); ++m )
  {
    if ( _Hw->_BlasEntries[m] )
    {
      meshToCompact[m] = static_cast<uint32_t>(validBlases.size());
      validBlases.push_back(_Hw->_BlasEntries[m]);
    }
  }

  std::vector<MTL::AccelerationStructureUserIDInstanceDescriptor> mtlInstances;
  mtlInstances.reserve(instances.size());

  for ( uint32_t i = 0u; i < static_cast<uint32_t>(instances.size()); ++i )
  {
    const GpuInstanceData & inst = instances[i];
    if ( inst._Visible == 0u )
      continue;

    uint32_t blasSlot = inst._MeshIndex;
    if ( ( i < _Hw->_InstanceExactBlasSlot.size() ) && ( _Hw->_InstanceExactBlasSlot[i] != UINT32_MAX ) )
      blasSlot = _Hw->_InstanceExactBlasSlot[i];
    if ( blasSlot >= meshToCompact.size() )
      continue;

    const uint32_t compactBlasIdx = meshToCompact[blasSlot];
    if ( compactBlasIdx == UINT32_MAX )
      continue;

    MTL::AccelerationStructureUserIDInstanceDescriptor desc = {};
    for ( int c = 0; c < 4; ++c )
    {
      desc.transformationMatrix.columns[c] = MTL::PackedFloat3(
        inst._WorldMatrix[c][0],
        inst._WorldMatrix[c][1],
        inst._WorldMatrix[c][2]);
    }
    desc.options = MTL::AccelerationStructureInstanceOptionDisableTriangleCulling
                 | MTL::AccelerationStructureInstanceOptionOpaque;
    desc.mask                            = inst._RayTraceMask & 0xFFu;
    desc.intersectionFunctionTableOffset = 0u;
    desc.accelerationStructureIndex      = compactBlasIdx;
    desc.userID                          = i;
    mtlInstances.push_back(desc);
  }

  if ( mtlInstances.empty() || validBlases.empty() )
  {
    devImpl->UpdateBindlessTlas(nullptr, {});
    return true;
  }

  NS::AutoreleasePool * pool = NS::AutoreleasePool::alloc()->init();
  MTL::Device * mtlDev = devImpl->_Device;

  const uint32_t instCount = static_cast<uint32_t>(mtlInstances.size());
  const uint64_t instBytes = mtlInstances.size() * sizeof(MTL::AccelerationStructureUserIDInstanceDescriptor);

  if ( !_Hw->_TlasInstanceBuffer || ( _Hw->_TlasInstanceCapacityBytes < instBytes ) )
  {
    if ( _Hw->_TlasInstanceBuffer )
      _Hw->_TlasInstanceBuffer->release();
    const uint64_t newCap = std::max<uint64_t>(instBytes * 2u, 64u * sizeof(MTL::AccelerationStructureUserIDInstanceDescriptor));
    _Hw->_TlasInstanceBuffer = mtlDev->newBuffer(static_cast<NS::UInteger>(newCap), MTL::ResourceStorageModeShared);
    if ( !_Hw->_TlasInstanceBuffer )
    {
      _Hw->_TlasInstanceCapacityBytes = 0u;
      pool->release();
      if ( oError ) *oError = "GpuAccelStruct::BuildHwTlas (Metal): failed to allocate instance buffer.";
      return false;
    }
    _Hw->_TlasInstanceCapacityBytes = newCap;
  }

  std::memcpy(_Hw->_TlasInstanceBuffer->contents(), mtlInstances.data(), static_cast<size_t>(instBytes));

  NS::Array * blasArray = NS::Array::array(
    reinterpret_cast<const NS::Object * const *>(validBlases.data()),
    static_cast<NS::UInteger>(validBlases.size()));

  MTL::InstanceAccelerationStructureDescriptor * tlasDesc =
    MTL::InstanceAccelerationStructureDescriptor::descriptor();
  tlasDesc->setInstanceDescriptorType(MTL::AccelerationStructureInstanceDescriptorTypeUserID);
  tlasDesc->setInstanceDescriptorBuffer(_Hw->_TlasInstanceBuffer);
  tlasDesc->setInstanceDescriptorStride(sizeof(MTL::AccelerationStructureUserIDInstanceDescriptor));
  tlasDesc->setInstanceCount(instCount);
  tlasDesc->setInstancedAccelerationStructures(blasArray);

  const MTL::AccelerationStructureSizes sizes = mtlDev->accelerationStructureSizes(tlasDesc);

  if ( !_Hw->_Tlas || ( _Hw->_TlasCapacityBytes < sizes.accelerationStructureSize ) )
  {
    _Device->WaitIdle();
    if ( _Hw->_Tlas )
    {
      _Hw->_Tlas->release();
      _Hw->_Tlas = nullptr;
    }
    const uint64_t allocSize = std::max<uint64_t>(sizes.accelerationStructureSize * 2u, 65536u);
    _Hw->_Tlas = mtlDev->newAccelerationStructure(static_cast<NS::UInteger>(allocSize));
    if ( !_Hw->_Tlas )
    {
      _Hw->_TlasCapacityBytes = 0u;
      pool->release();
      if ( oError ) *oError = "GpuAccelStruct::BuildHwTlas (Metal): newAccelerationStructure failed.";
      return false;
    }
    _Hw->_TlasCapacityBytes = allocSize;
  }

  const uint64_t neededScratch = std::max<uint64_t>(sizes.buildScratchBufferSize, 256u);
  if ( !_Hw->_TlasScratchBuffer || ( _Hw->_TlasScratchCapacityBytes < neededScratch ) )
  {
    if ( _Hw->_TlasScratchBuffer )
      _Hw->_TlasScratchBuffer->release();
    const uint64_t newScratchCap = std::max<uint64_t>(neededScratch * 2u, 65536u);
    _Hw->_TlasScratchBuffer = mtlDev->newBuffer(static_cast<NS::UInteger>(newScratchCap), MTL::ResourceStorageModePrivate);
    if ( !_Hw->_TlasScratchBuffer )
    {
      _Hw->_TlasScratchCapacityBytes = 0u;
      pool->release();
      if ( oError ) *oError = "GpuAccelStruct::BuildHwTlas (Metal): scratch buffer allocation failed.";
      return false;
    }
    _Hw->_TlasScratchCapacityBytes = newScratchCap;
  }

  MTL::CommandBuffer * cmdBuf = devImpl->_CommandQueue->commandBuffer();
  MTL::AccelerationStructureCommandEncoder * enc = cmdBuf ? cmdBuf->accelerationStructureCommandEncoder() : nullptr;
  if ( !enc )
  {
    pool->release();
    if ( oError ) *oError = "GpuAccelStruct::BuildHwTlas (Metal): accelerationStructureCommandEncoder failed.";
    return false;
  }

  enc->buildAccelerationStructure(_Hw->_Tlas, tlasDesc, _Hw->_TlasScratchBuffer, 0u);
  enc->endEncoding();
  cmdBuf->commit();
  cmdBuf->waitUntilCompleted();
  const bool ok = ( cmdBuf->status() == MTL::CommandBufferStatusCompleted );
  pool->release();

  if ( !ok )
  {
    if ( oError ) *oError = "GpuAccelStruct::BuildHwTlas (Metal): GPU TLAS build failed.";
    return false;
  }

  devImpl->UpdateBindlessTlas(_Hw->_Tlas, validBlases);
  return true;
#else
  (void)iScene; (void)oError;
  return true;
#endif
}

// ----------------------------------------------------------------------------
// Helpers & Accessors
// ----------------------------------------------------------------------------

bool GpuAccelStruct::UploadStorageBuffer( Gpu::BufferHandle & ioBuffer, const void * iData, uint64_t iSizeBytes ) const
{
  if ( !_Device || !iData || ( iSizeBytes == 0u ) )
    return false;

  if ( ioBuffer.IsValid() && ( _Device->GetBufferSize(ioBuffer) < iSizeBytes ) )
  {
    _Device->DestroyBuffer(ioBuffer);
    ioBuffer = Gpu::BufferHandle::Invalid();
  }

  if ( !ioBuffer.IsValid() )
  {
    Gpu::BufferDesc desc;
    desc._Size        = std::max<uint64_t>(iSizeBytes + (iSizeBytes / 2u), 1024u);
    desc._Usage       = Gpu::BufferUsage::Storage | Gpu::BufferUsage::ShaderDeviceAddress | Gpu::BufferUsage::TransferSrc | Gpu::BufferUsage::TransferDst;
    desc._MemoryUsage = Gpu::MemoryUsage::CpuToGpu;
    ioBuffer = _Device->CreateBuffer(desc);
  }

  return ioBuffer.IsValid() && _Device->UploadBuffer(ioBuffer, iData, static_cast<size_t>(iSizeBytes));
}

void GpuAccelStruct::RefreshComputeAddresses() const
{
  if ( !_Device )
    return;

  _ComputeAddresses._TlasNodesAddr       = _TlasNodesBuffer.IsValid()       ? _Device->GetBufferDeviceAddress(_TlasNodesBuffer)       : 0u;
  _ComputeAddresses._TlasInstIndicesAddr = _TlasInstIndicesBuffer.IsValid() ? _Device->GetBufferDeviceAddress(_TlasInstIndicesBuffer) : 0u;
  _ComputeAddresses._BvhInstancesAddr    = _BvhInstancesBuffer.IsValid()    ? _Device->GetBufferDeviceAddress(_BvhInstancesBuffer)    : 0u;
  _ComputeAddresses._BlasNodesAddr       = _BlasNodesBuffer.IsValid()       ? _Device->GetBufferDeviceAddress(_BlasNodesBuffer)       : 0u;
  _ComputeAddresses._BlasTriIndicesAddr  = _BlasTriIndicesBuffer.IsValid()  ? _Device->GetBufferDeviceAddress(_BlasTriIndicesBuffer)  : 0u;
  _ComputeAddresses._TlasNodeCount       = static_cast<uint32_t>(_CpuTlasNodes.size());
  _ComputeAddresses._BvhInstanceCount    = static_cast<uint32_t>(_CpuBvhInstances.size());
}

bool GpuAccelStruct::HasHwTlas() const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  return _Hw && ( _Hw->_TlasHandle != VK_NULL_HANDLE );
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
  return _Hw && ( _Hw->_Tlas != nullptr );
#else
  return false;
#endif
}

uint64_t GpuAccelStruct::GetHwTlasDeviceAddress() const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  return _Hw ? _Hw->_TlasDeviceAddress : 0u;
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
  return ( _Hw && _Hw->_Tlas ) ? _Hw->_Tlas->gpuResourceID()._impl : 0u;
#else
  return 0u;
#endif
}

uint32_t GpuAccelStruct::GetHwBlasCount() const
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  return _Hw ? static_cast<uint32_t>(_Hw->_BlasEntries.size()) : 0u;
#elif defined(RTRT_HAS_METAL) && RTRT_HAS_METAL
  return _Hw ? static_cast<uint32_t>(_Hw->_BlasEntries.size()) : 0u;
#else
  return 0u;
#endif
}

} // namespace RTRT::Render
