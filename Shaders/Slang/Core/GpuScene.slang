// Shared GPU Scene data structures (byte-for-byte compatible with Engine/include/RTRT/Render/GpuSceneTypes.h)

module GpuScene;

public struct GpuVertex
{
  public float3 _Position;
  public float  _U;
  public float3 _Normal;
  public float  _V;
};

public struct GpuSkinVertex
{
  public uint4  _Joints;
  public float4 _Weights;
};

public struct GpuMeshHeader
{
  public uint   _VertexOffset;
  public uint   _VertexCount;
  public uint   _IndexOffset;
  public uint   _IndexCount;

  public uint   _SkinVertexOffset;
  public uint   _Flags;
  public uint   _Pad0;
  public uint   _Pad1;

  public float3 _BoundsMin;
  public uint   _Pad2;
  public float3 _BoundsMax;
  public uint   _Pad3;
};

public struct GpuMaterialData
{
  public float3 _Albedo;
  public float  _Metallic;

  public float3 _Emission;
  public float  _Roughness;

  public float3 _MediumColor;
  public float  _MediumDensity;

  public float  _Anisotropic;
  public float  _Subsurface;
  public float  _SpecTint;
  public float  _Sheen;

  public float  _SheenTint;
  public float  _Clearcoat;
  public float  _ClearcoatGloss;
  public float  _SpecTrans;

  public float  _IOR;
  public float  _Opacity;
  public float  _AlphaCutoff;
  public float  _Reflectance;

  public uint   _BaseColorTexIdx;
  public uint   _MetalRoughTexIdx;
  public uint   _NormalTexIdx;
  public uint   _EmissionTexIdx;

  public uint   _AlphaMode;
  public uint   _MediumType;
  public float  _MediumAnisotropy;
  public uint   _Flags;
};

public struct GpuInstanceData
{
  public float4x4 _WorldMatrix;
  public float4x4 _PrevWorldMatrix;

  public uint     _MeshIndex;
  public uint     _MaterialIndex;
  public uint     _VertexOffset;
  public uint     _IndexOffset;

  public uint     _IndexCount;
  public uint     _Visible;
  public uint     _RayTraceMask;
  public uint     _Flags;
};

public struct GpuLightData
{
  public float3 _Position;
  public uint   _Type;

  public float3 _Emission;
  public float  _Intensity;

  public float3 _DirU;
  public float  _Radius;

  public float3 _DirV;
  public float  _Area;
};

public struct GpuSceneAddresses
{
  public GpuVertex *       _Vertices;
  public uint *            _Indices;
  public GpuSkinVertex *   _SkinVertices;
  public GpuMeshHeader *   _MeshHeaders;

  public GpuMaterialData * _Materials;
  public GpuInstanceData * _Instances;
  public GpuLightData *    _Lights;
  public uint              _InstanceCount;
  public uint              _MaterialCount;

  public uint              _LightCount;
  public uint              _EnvMapTexIdx;
  public uint              _EnvMapCdfTexIdx;
  public uint              _DefaultSamplerIdx;
};
