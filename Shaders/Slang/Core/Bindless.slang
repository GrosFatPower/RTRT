// Shared cross-backend bindless descriptor heap (Vulkan Set 0 / Metal Tier 2 Argument Buffer)

module Bindless;

#if defined(RTRT_BACKEND_METAL)

public struct BindlessHeap
{
  public Texture2D                       _Textures[4096];
  public SamplerState                    _Samplers[64];
  public RaytracingAccelerationStructure _Tlas;
};

public ParameterBlock<BindlessHeap> gBindless;

public Texture2D GetBindlessTexture( uint iIndex )
{
  return gBindless._Textures[NonUniformResourceIndex(iIndex)];
}

public SamplerState GetBindlessSampler( uint iIndex )
{
  return gBindless._Samplers[NonUniformResourceIndex(iIndex)];
}

public RaytracingAccelerationStructure GetSceneTlas()
{
  return gBindless._Tlas;
}

#else

[[vk::binding(0, 0)]]
public Texture2D gBindlessTextures[];

[[vk::binding(1, 0)]]
public SamplerState gBindlessSamplers[];

#if defined(USE_HW_RAY_QUERY) && USE_HW_RAY_QUERY
[[vk::binding(2, 0)]]
public RaytracingAccelerationStructure gSceneTlas;
#endif

public Texture2D GetBindlessTexture( uint iIndex )
{
  return gBindlessTextures[NonUniformResourceIndex(iIndex)];
}

public SamplerState GetBindlessSampler( uint iIndex )
{
  return gBindlessSamplers[NonUniformResourceIndex(iIndex)];
}

#if defined(USE_HW_RAY_QUERY) && USE_HW_RAY_QUERY
public RaytracingAccelerationStructure GetSceneTlas()
{
  return gSceneTlas;
}
#endif

#endif // RTRT_BACKEND_METAL
