// Edge-Stopping Spatial Denoiser for Hybrid RT (Normal + LinearViewZ guided bilateral filter)
// Follows the NRD SIGMA/REBLUR input contract (NormalRoughness, EmissionViewZ, ShadowMask, DiffuseGI, SpecularRefl).

[[vk::binding(0, 0)]]
Texture2D gBindlessTextures[];

[[vk::binding(1, 0)]]
SamplerState gBindlessSamplers[];

struct HybridDenoiserParamsGpu
{
  uint     _Width;
  uint     _Height;
  uint     _NormalRoughTexIdx;
  uint     _EmissionViewZTexIdx;
  uint     _SamplerIdx;
  uint     _StepSize;
  uint     _FilterShadow;
  uint     _FilterGiRefl;

  uint64_t _ShadowInAddr;
  uint64_t _ShadowOutAddr;
  uint64_t _DiffuseGiInAddr;
  uint64_t _DiffuseGiOutAddr;
  uint64_t _SpecularReflInAddr;
  uint64_t _SpecularReflOutAddr;

  property float *  _ShadowIn        { get { return (float *)_ShadowInAddr; } }
  property float *  _ShadowOut       { get { return (float *)_ShadowOutAddr; } }
  property float4 * _DiffuseGiIn     { get { return (float4 *)_DiffuseGiInAddr; } }
  property float4 * _DiffuseGiOut    { get { return (float4 *)_DiffuseGiOutAddr; } }
  property float4 * _SpecularReflIn  { get { return (float4 *)_SpecularReflInAddr; } }
  property float4 * _SpecularReflOut { get { return (float4 *)_SpecularReflOutAddr; } }
};

struct HybridDenoiserPush
{
  HybridDenoiserParamsGpu * _Params;
};

[[vk::push_constant]]
HybridDenoiserPush gPush;

[shader("compute")]
[numthreads(8, 8, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  HybridDenoiserParamsGpu p = gPush._Params[0];
  if ( ( iTid.x >= p._Width ) || ( iTid.y >= p._Height ) )
    return;

  uint centerIdx = iTid.y * p._Width + iTid.x;
  SamplerState samp = gBindlessSamplers[NonUniformResourceIndex(p._SamplerIdx)];
  float2 invSize = 1.0f / float2(p._Width, p._Height);

  float2 centerUv  = (float2(iTid.xy) + 0.5f) * invSize;
  float4 centerNR  = gBindlessTextures[NonUniformResourceIndex(p._NormalRoughTexIdx)].SampleLevel(samp, centerUv, 0.0f);
  float3 centerN   = normalize(centerNR.xyz);
  float  centerR   = centerNR.w;
  float  centerZ   = gBindlessTextures[NonUniformResourceIndex(p._EmissionViewZTexIdx)].SampleLevel(samp, centerUv, 0.0f).w;

  static const float kKernel[3] = { 0.25f, 0.5f, 0.25f };
  int step = int(max(p._StepSize, 1u));

  float  sumShadow = 0.0f;
  float3 sumGi     = float3(0.0f);
  float3 sumRefl   = float3(0.0f);
  float  sumW      = 0.0f;
  float  sumWRefl  = 0.0f;

  for ( int dy = -1; dy <= 1; ++dy )
  {
    int sy = clamp(int(iTid.y) + dy * step, 0, int(p._Height) - 1);
    for ( int dx = -1; dx <= 1; ++dx )
    {
      int sx = clamp(int(iTid.x) + dx * step, 0, int(p._Width) - 1);
      uint sIdx = uint(sy) * p._Width + uint(sx);
      float2 sUv = (float2(sx, sy) + 0.5f) * invSize;

      float4 sNR = gBindlessTextures[NonUniformResourceIndex(p._NormalRoughTexIdx)].SampleLevel(samp, sUv, 0.0f);
      float3 sN  = normalize(sNR.xyz);
      float  sR  = sNR.w;
      float  sZ  = gBindlessTextures[NonUniformResourceIndex(p._EmissionViewZTexIdx)].SampleLevel(samp, sUv, 0.0f).w;

      float wSpatial = kKernel[dx + 1] * kKernel[dy + 1];
      float wNormal  = pow(max(dot(centerN, sN), 0.0f), 16.0f);
      float wDepth   = exp(-abs(centerZ - sZ) / max(abs(centerZ) * 0.1f, 0.05f));
      float wRough   = exp(-abs(centerR - sR) * 12.0f);
      float w        = wSpatial * wNormal * wDepth;
      float wRefl    = w * wRough;

      if ( p._FilterShadow != 0u )
        sumShadow += p._ShadowIn[sIdx] * w;
      if ( p._FilterGiRefl != 0u )
      {
        sumGi   += p._DiffuseGiIn[sIdx].rgb * w;
        sumRefl += p._SpecularReflIn[sIdx].rgb * wRefl;
      }
      sumW     += w;
      sumWRefl += wRefl;
    }
  }

  float invW     = 1.0f / max(sumW, 1e-6f);
  float invWRefl = 1.0f / max(sumWRefl, 1e-6f);
  if ( p._FilterShadow != 0u )
    p._ShadowOut[centerIdx] = sumShadow * invW;
  if ( p._FilterGiRefl != 0u )
  {
    p._DiffuseGiOut[centerIdx]    = float4(sumGi * invW, 1.0f);
    p._SpecularReflOut[centerIdx] = float4(sumRefl * invWRefl, 1.0f);
  }
}
