// Vulkan 1.3 Selection Silhouette Mask Pass (Vertex-pulling via BDA)
// Rasterizes selected mesh instances into an R8Unorm mask texture (always-visible, no depth test).

import ClipSpace;
import GpuScene;

struct SelectionMaskPushParams
{
  GpuVertex *       _Vertices;
  GpuInstanceData * _Instances;
  float4x4          _ViewProj;
  uint              _InstanceIndex;
  uint              _Pad0;
  uint              _Pad1;
  uint              _Pad2;
};

[[vk::push_constant]]
SelectionMaskPushParams gPush;

[shader("vertex")]
float4 VSMain( uint iVertexId : SV_VertexID ) : SV_Position
{
  GpuInstanceData inst = gPush._Instances[gPush._InstanceIndex];
  GpuVertex v = gPush._Vertices[inst._VertexOffset + iVertexId];

  float4 worldPos = mul(inst._WorldMatrix, float4(v._Position, 1.0f));
  float4 clipPos  = mul(gPush._ViewProj, worldPos);
  return ClipPosToApi(clipPos);
}

[shader("fragment")]
float4 FSMain() : SV_Target0
{
  return float4(1.0f, 0.0f, 0.0f, 1.0f);
}
