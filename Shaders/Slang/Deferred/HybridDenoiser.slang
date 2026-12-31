// SVGF Variance-Guided Edge-Stopping À-Trous Spatial Denoiser for Hybrid RT
// Filters ShadowMask, DiffuseGI (rgba = irradiance + skyVis), and SpecularRefl with Normal + LinearViewZ + Variance guidance.

import Bindless;

struct HybridDenoiserParamsGpu
{
  uint     _Width;
  uint     _Height;
  uint     _NormalRoughTexIdx;
  uint     _EmissionViewZTexIdx;

  uint     _SamplerIdx;
  uint     _StepSize;
  uint     _FilterShadow;
  uint     _FilterGiRefl; // bit 0: Diffuse GI (rgba), bit 1: Specular Reflections (rgb)

  uint64_t _ShadowInAddr;
  uint64_t _ShadowOutAddr;
  uint64_t _DiffuseGiInAddr;
  uint64_t _DiffuseGiOutAddr;
  uint64_t _SpecularReflInAddr;
  uint64_t _SpecularReflOutAddr;
  uint64_t _HistoryVarAddr;
  uint64_t _Pad0;

  property float *  _ShadowIn        { get { return (float *)_ShadowInAddr; } }
  property float *  _ShadowOut       { get { return (float *)_ShadowOutAddr; } }
  property float4 * _DiffuseGiIn     { get { return (float4 *)_DiffuseGiInAddr; } }
  property float4 * _DiffuseGiOut    { get { return (float4 *)_DiffuseGiOutAddr; } }
  property float4 * _SpecularReflIn  { get { return (float4 *)_SpecularReflInAddr; } }
  property float4 * _SpecularReflOut { get { return (float4 *)_SpecularReflOutAddr; } }
  property float2 * _HistoryVar      { get { return (float2 *)_HistoryVarAddr; } }
};

struct HybridDenoiserPush
{
  HybridDenoiserParamsGpu * _Params;
};

[[vk::push_constant]]
HybridDenoiserPush gPush;

float ComputeLuminance( float3 iRgb )
{
  return dot(iRgb, float3(0.2126f, 0.7152f, 0.0722f));
}

[shader("compute")]
[numthreads(8, 8, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  HybridDenoiserParamsGpu p = gPush._Params[0];
  if ( ( iTid.x >= p._Width ) || ( iTid.y >= p._Height ) )
    return;

  uint centerIdx = iTid.y * p._Width + iTid.x;
  SamplerState samp = GetBindlessSampler(p._SamplerIdx);
  float2 invSize = 1.0f / float2(p._Width, p._Height);

  float2 centerUv  = (float2(iTid.xy) + 0.5f) * invSize;
  float4 centerNR  = GetBindlessTexture(p._NormalRoughTexIdx).SampleLevel(samp, centerUv, 0.0f);
  float3 centerN   = normalize(centerNR.xyz);
  float  centerR   = centerNR.w;
  float  centerZ   = GetBindlessTexture(p._EmissionViewZTexIdx).SampleLevel(samp, centerUv, 0.0f).w;

  static const float kKernel[3] = { 0.25f, 0.5f, 0.25f };
  int step = int(max(p._StepSize, 1u));

  bool doShadow = ( p._FilterShadow != 0u );
  bool doGi     = ( ( p._FilterGiRefl & 1u ) != 0u );
  bool doRefl   = ( ( p._FilterGiRefl & 2u ) != 0u );

  float centerLuma = 0.0f;
  float invPhiLuma = 0.0f;
  if ( doGi )
  {
    centerLuma = ComputeLuminance(max(p._DiffuseGiIn[centerIdx].rgb, float3(0.0f)));
    float histLen  = 1.0f;
    float variance = 0.25f;
    if ( p._HistoryVarAddr != 0u )
    {
      float2 hv = p._HistoryVar[centerIdx];
      histLen  = hv.x;
      variance = hv.y;
    }
    // A single sample has zero measured variance. Rely on geometry until moments converge.
    float sigmaL = sqrt(max(variance, 0.0f));
    if ( histLen < 4.0f )
      sigmaL = max(sigmaL, 0.25f);
    float phiL   = ( histLen < 4.0f ) ? 6.0f : 3.5f;
    invPhiLuma   = 1.0f / max(phiL * sigmaL + 1e-3f, 1e-3f);
  }

  float  sumShadow = 0.0f;
  float4 sumGi     = float4(0.0f);
  float3 sumRefl   = float3(0.0f);
  float  sumW      = 0.0f;
  float  sumWGi    = 0.0f;
  float  sumWRefl  = 0.0f;

  for ( int dy = -1; dy <= 1; ++dy )
  {
    int sy = clamp(int(iTid.y) + dy * step, 0, int(p._Height) - 1);
    for ( int dx = -1; dx <= 1; ++dx )
    {
      int sx = clamp(int(iTid.x) + dx * step, 0, int(p._Width) - 1);
      uint sIdx = uint(sy) * p._Width + uint(sx);
      float2 sUv = (float2(sx, sy) + 0.5f) * invSize;

      float4 sNR = GetBindlessTexture(p._NormalRoughTexIdx).SampleLevel(samp, sUv, 0.0f);
      float3 sN  = normalize(sNR.xyz);
      float  sR  = sNR.w;
      float  sZ  = GetBindlessTexture(p._EmissionViewZTexIdx).SampleLevel(samp, sUv, 0.0f).w;

      float wSpatial = kKernel[dx + 1] * kKernel[dy + 1];
      float wNormal  = pow(max(dot(centerN, sN), 0.0f), 16.0f);
      float wDepth   = exp(-abs(centerZ - sZ) / max(abs(centerZ) * 0.1f, 0.05f));
      float wRough   = exp(-abs(centerR - sR) * 12.0f);
      float w        = wSpatial * wNormal * wDepth;
      float wRefl    = w * wRough;

      if ( doShadow )
        sumShadow += p._ShadowIn[sIdx] * w;

      if ( doGi )
      {
        float4 sGi   = p._DiffuseGiIn[sIdx];
        float  sLuma = ComputeLuminance(max(sGi.rgb, float3(0.0f)));
        float  wLuma = exp(-abs(centerLuma - sLuma) * invPhiLuma);
        float  wGi   = w * wLuma;
        sumGi  += sGi * wGi;
        sumWGi += wGi;
      }

      if ( doRefl )
        sumRefl += p._SpecularReflIn[sIdx].rgb * wRefl;

      sumW     += w;
      sumWRefl += wRefl;
    }
  }

  float invW     = 1.0f / max(sumW, 1e-6f);
  float invWGi   = 1.0f / max(sumWGi, 1e-6f);
  float invWRefl = 1.0f / max(sumWRefl, 1e-6f);
  if ( doShadow )
    p._ShadowOut[centerIdx] = sumShadow * invW;
  if ( doGi )
    p._DiffuseGiOut[centerIdx] = sumGi * invWGi;
  if ( doRefl )
    p._SpecularReflOut[centerIdx] = float4(sumRefl * invWRefl, p._SpecularReflIn[centerIdx].w);
}
