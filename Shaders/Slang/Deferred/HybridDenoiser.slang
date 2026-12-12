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

  float *  _ShadowIn;
  float *  _ShadowOut;
  float4 * _DiffuseGiIn;
  float4 * _DiffuseGiOut;
  float4 * _SpecularReflIn;
  float4 * _SpecularReflOut;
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

  float2 centerUv = (float2(iTid.xy) + 0.5f) * invSize;
  float3 centerN  = normalize(gBindlessTextures[NonUniformResourceIndex(p._NormalRoughTexIdx)].SampleLevel(samp, centerUv, 0.0f).xyz);
  float  centerZ  = gBindlessTextures[NonUniformResourceIndex(p._EmissionViewZTexIdx)].SampleLevel(samp, centerUv, 0.0f).w;

  static const float kKernel[3] = { 0.25f, 0.5f, 0.25f };
  int step = int(max(p._StepSize, 1u));

  float  sumShadow = 0.0f;
  float3 sumGi     = float3(0.0f);
  float3 sumRefl   = float3(0.0f);
  float  sumW      = 0.0f;

  for ( int dy = -1; dy <= 1; ++dy )
  {
    int sy = clamp(int(iTid.y) + dy * step, 0, int(p._Height) - 1);
    for ( int dx = -1; dx <= 1; ++dx )
    {
      int sx = clamp(int(iTid.x) + dx * step, 0, int(p._Width) - 1);
      uint sIdx = uint(sy) * p._Width + uint(sx);
      float2 sUv = (float2(sx, sy) + 0.5f) * invSize;

      float3 sN = normalize(gBindlessTextures[NonUniformResourceIndex(p._NormalRoughTexIdx)].SampleLevel(samp, sUv, 0.0f).xyz);
      float  sZ = gBindlessTextures[NonUniformResourceIndex(p._EmissionViewZTexIdx)].SampleLevel(samp, sUv, 0.0f).w;

      float wSpatial = kKernel[dx + 1] * kKernel[dy + 1];
      float wNormal  = pow(max(dot(centerN, sN), 0.0f), 16.0f);
      float wDepth   = exp(-abs(centerZ - sZ) / max(abs(centerZ) * 0.1f, 0.05f));
      float w        = wSpatial * wNormal * wDepth;

      if ( p._FilterShadow != 0u )
        sumShadow += p._ShadowIn[sIdx] * w;
      if ( p._FilterGiRefl != 0u )
      {
        sumGi   += p._DiffuseGiIn[sIdx].rgb * w;
        sumRefl += p._SpecularReflIn[sIdx].rgb * w;
      }
      sumW += w;
    }
  }

  float invW = 1.0f / max(sumW, 1e-6f);
  if ( p._FilterShadow != 0u )
    p._ShadowOut[centerIdx] = sumShadow * invW;
  if ( p._FilterGiRefl != 0u )
  {
    p._DiffuseGiOut[centerIdx]    = float4(sumGi * invW, 1.0f);
    p._SpecularReflOut[centerIdx] = float4(sumRefl * invW, 1.0f);
  }
}
