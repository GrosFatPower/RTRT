// Opaque depth-only sun casters, including vertices produced by GPU skinning.
import ClipSpace;
import GpuScene;

struct SunShadowPush
{
  float4x4          _LightViewProj;
  GpuVertex *       _Vertices;
  GpuInstanceData * _Instances;
  uint              _InstanceIndex;
};

[[vk::push_constant]]
SunShadowPush gPush;

[shader("vertex")]
float4 VSMain( uint iVertexId : SV_VertexID ) : SV_Position
{
  GpuInstanceData inst = gPush._Instances[gPush._InstanceIndex];
  float3 pos = gPush._Vertices[inst._VertexOffset + iVertexId]._Position;
  return ClipPosToApi(mul(gPush._LightViewProj, mul(inst._WorldMatrix, float4(pos, 1.0f))));
}

[shader("fragment")]
void FSMain()
{
}
