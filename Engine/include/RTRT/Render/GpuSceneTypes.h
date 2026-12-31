#ifndef _RTRT_Render_GpuSceneTypes_
#define _RTRT_Render_GpuSceneTypes_

#include "MathUtil.h"

#include <cstdint>

namespace RTRT::Render
{

// ----------------------------------------------------------------------------
// Shared CPU/GPU Scene Buffer Layouts (must match Shaders/Slang/Core/GpuScene.slang)
// ----------------------------------------------------------------------------

struct alignas(16) GpuVertex
{
  float _PosX = 0.0f;
  float _PosY = 0.0f;
  float _PosZ = 0.0f;
  float _U    = 0.0f;

  float _NormX = 0.0f;
  float _NormY = 1.0f;
  float _NormZ = 0.0f;
  float _V     = 0.0f;
};
static_assert(sizeof(GpuVertex) == 32u, "GpuVertex must be 32 bytes");

struct alignas(16) GpuSkinVertex
{
  uint32_t _Joints[4]  = { 0u, 0u, 0u, 0u };
  float    _Weights[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
};
static_assert(sizeof(GpuSkinVertex) == 32u, "GpuSkinVertex must be 32 bytes");

struct alignas(16) GpuMeshHeader
{
  uint32_t _VertexOffset     = 0u;
  uint32_t _VertexCount      = 0u;
  uint32_t _IndexOffset      = 0u;
  uint32_t _IndexCount       = 0u;

  uint32_t _SkinVertexOffset = 0xFFFFFFFFu;
  uint32_t _Flags            = 0u;
  uint32_t _Pad0             = 0u;
  uint32_t _Pad1             = 0u;

  float    _BoundsMin[3]     = { 0.0f, 0.0f, 0.0f };
  uint32_t _Pad2             = 0u;
  float    _BoundsMax[3]     = { 0.0f, 0.0f, 0.0f };
  uint32_t _Pad3             = 0u;
};
static_assert(sizeof(GpuMeshHeader) == 64u, "GpuMeshHeader must be 64 bytes");

struct alignas(16) GpuMaterialData
{
  float    _Albedo[3]         = { 1.0f, 1.0f, 1.0f };
  float    _Metallic          = 0.0f;

  float    _Emission[3]       = { 0.0f, 0.0f, 0.0f };
  float    _Roughness         = 0.5f;

  float    _MediumColor[3]    = { 1.0f, 1.0f, 1.0f };
  float    _MediumDensity     = 0.0f;

  float    _Anisotropic       = 0.0f;
  float    _Subsurface        = 0.0f;
  float    _SpecTint          = 0.0f;
  float    _Sheen             = 0.0f;

  float    _SheenTint         = 0.0f;
  float    _Clearcoat         = 0.0f;
  float    _ClearcoatGloss    = 0.0f;
  float    _SpecTrans         = 0.0f;

  float    _IOR               = 1.5f;
  float    _Opacity           = 1.0f;
  float    _AlphaCutoff       = 0.0f;
  float    _Reflectance       = 0.5f;

  uint32_t _BaseColorTexIdx   = 0xFFFFFFFFu;
  uint32_t _MetalRoughTexIdx  = 0xFFFFFFFFu;
  uint32_t _NormalTexIdx      = 0xFFFFFFFFu;
  uint32_t _EmissionTexIdx    = 0xFFFFFFFFu;

  uint32_t _AlphaMode         = 0u;
  uint32_t _MediumType        = 0u;
  float    _MediumAnisotropy  = 0.0f;
  uint32_t _Flags             = 0u; // bit 0: UseOrmOcclusion, bits 8..15: UNORM occlusion strength
};
static_assert(sizeof(GpuMaterialData) == 128u, "GpuMaterialData must be 128 bytes");

static constexpr uint32_t kGpuMaterialFlag_UseOrmOcclusion = 1u << 0;

struct alignas(16) GpuInstanceData
{
  Mat4x4   _WorldMatrix     = Mat4x4(1.0f);
  Mat4x4   _PrevWorldMatrix = Mat4x4(1.0f);

  uint32_t _MeshIndex       = 0u;
  uint32_t _MaterialIndex   = 0u;
  uint32_t _VertexOffset    = 0u;
  uint32_t _IndexOffset     = 0u;

  uint32_t _IndexCount      = 0u;
  uint32_t _Visible         = 1u;
  uint32_t _RayTraceMask    = 0xFFu;
  uint32_t _Flags           = 0u; // bit 0: CastShadow, bit 1: Skinned, bit 2: Transparent, bit 3: OceanWater, bit 4: ReceivesDecals, bit 5: ViewModelFill
};
static_assert(sizeof(GpuInstanceData) == 160u, "GpuInstanceData must be 160 bytes");

struct alignas(16) GpuLightData
{
  float    _Position[3] = { 0.0f, 0.0f, 0.0f };
  uint32_t _Type        = 0u;

  float    _Emission[3] = { 1.0f, 1.0f, 1.0f };
  float    _Intensity   = 1.0f;

  float    _DirU[3]     = { 1.0f, 0.0f, 0.0f };
  float    _Radius      = 1.0f;

  float    _DirV[3]     = { 0.0f, 0.0f, 1.0f };
  float    _Area        = 1.0f;
};
static_assert(sizeof(GpuLightData) == 64u, "GpuLightData must be 64 bytes");

struct alignas(16) GpuSceneAddresses
{
  uint64_t _VerticesAddr     = 0u;
  uint64_t _IndicesAddr      = 0u;
  uint64_t _SkinVerticesAddr = 0u;
  uint64_t _MeshHeadersAddr  = 0u;

  uint64_t _MaterialsAddr    = 0u;
  uint64_t _InstancesAddr    = 0u;
  uint64_t _LightsAddr       = 0u;
  uint32_t _InstanceCount    = 0u;
  uint32_t _MaterialCount    = 0u;

  uint32_t _LightCount       = 0u;
  uint32_t _EnvMapTexIdx     = 0xFFFFFFFFu;
  uint32_t _EnvMapCdfTexIdx  = 0xFFFFFFFFu;
  uint32_t _DefaultSamplerIdx = 0u;
};
static_assert(sizeof(GpuSceneAddresses) == 80u, "GpuSceneAddresses must be 80 bytes");

} // namespace RTRT::Render

#endif // _RTRT_Render_GpuSceneTypes_
