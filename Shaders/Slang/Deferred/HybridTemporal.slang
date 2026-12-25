// SVGF-Style Temporal Reprojection Pass for Hybrid RT Diffuse GI + Sky Visibility
// Uses 2x2 bilinear reprojection over G-Buffer motion vectors (curUV - prevUV),
// normal + linear ViewZ disocclusion rejection, 48-frame stationary history, and luminance moments.

import Bindless;

struct HybridTemporalParamsGpu
{
  uint     _Width;
  uint     _Height;
  uint     _NormalRoughTexIdx;
  uint     _EmissionViewZTexIdx;

  uint     _MotionTexIdx;
  uint     _SamplerIdx;
  uint     _ResetHistory;
  uint     _Pad0;

  uint64_t _RawGiInAddr;
  uint64_t _PrevGiInAddr;
  uint64_t _CurGiOutAddr;
  uint64_t _PrevNormalViewZInAddr;
  uint64_t _CurNormalViewZOutAddr;
  uint64_t _PrevHistoryVarInAddr;
  uint64_t _CurHistoryVarOutAddr;
  uint64_t _PrevMomentsInAddr;
  uint64_t _CurMomentsOutAddr;
  uint64_t _Pad1;

  property float4 * _RawGiIn           { get { return (float4 *)_RawGiInAddr; } }
  property float4 * _PrevGiIn          { get { return (float4 *)_PrevGiInAddr; } }
  property float4 * _CurGiOut          { get { return (float4 *)_CurGiOutAddr; } }
  property float4 * _PrevNormalViewZIn { get { return (float4 *)_PrevNormalViewZInAddr; } }
  property float4 * _CurNormalViewZOut { get { return (float4 *)_CurNormalViewZOutAddr; } }
  property float2 * _PrevHistoryVarIn  { get { return (float2 *)_PrevHistoryVarInAddr; } }
  property float2 * _CurHistoryVarOut  { get { return (float2 *)_CurHistoryVarOutAddr; } }
  property float2 * _PrevMomentsIn     { get { return (float2 *)_PrevMomentsInAddr; } }
  property float2 * _CurMomentsOut     { get { return (float2 *)_CurMomentsOutAddr; } }
};

struct HybridTemporalPush
{
  HybridTemporalParamsGpu * _Params;
};

[[vk::push_constant]]
HybridTemporalPush gPush;

float ComputeLuminance( float3 iRgb )
{
  return dot(iRgb, float3(0.2126f, 0.7152f, 0.0722f));
}

[shader("compute")]
[numthreads(8, 8, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  HybridTemporalParamsGpu p = gPush._Params[0];
  if ( ( iTid.x >= p._Width ) || ( iTid.y >= p._Height ) )
    return;

  uint pixelIdx = iTid.y * p._Width + iTid.x;
  SamplerState samp = GetBindlessSampler(p._SamplerIdx);
  float2 dims   = float2(float(p._Width), float(p._Height));
  float2 curUv  = (float2(iTid.xy) + 0.5f) / dims;

  float4 curNR  = GetBindlessTexture(p._NormalRoughTexIdx).SampleLevel(samp, curUv, 0.0f);
  float  curZ   = GetBindlessTexture(p._EmissionViewZTexIdx).SampleLevel(samp, curUv, 0.0f).w;
  float2 motion = GetBindlessTexture(p._MotionTexIdx).SampleLevel(samp, curUv, 0.0f).xy;
  float  nLen   = length(curNR.xyz);
  float3 curN   = ( nLen > 1e-4f ) ? ( curNR.xyz / nLen ) : float3(0.0f, 0.0f, 0.0f);
  float4 rawGi  = p._RawGiIn[pixelIdx];

  // Store current-frame geometry signature for next frame's disocclusion check
  p._CurNormalViewZOut[pixelIdx] = float4(curN, curZ);

  // Sky / empty G-Buffer pixel
  if ( ( nLen <= 1e-4f ) || ( curZ <= 1e-5f ) )
  {
    p._CurGiOut[pixelIdx]         = float4(0.0f, 0.0f, 0.0f, 1.0f);
    p._CurHistoryVarOut[pixelIdx] = float2(0.0f, 0.0f);
    p._CurMomentsOut[pixelIdx]    = float2(0.0f, 0.0f);
    return;
  }

  float  rawLuma    = ComputeLuminance(max(rawGi.rgb, float3(0.0f)));
  float2 rawMoments = float2(rawLuma, rawLuma * rawLuma);

  float4 outGi      = rawGi;
  float2 outMoments = rawMoments;
  float  histLen    = 1.0f;

  if ( p._ResetHistory == 0u )
  {
    float2 prevUv = curUv - motion;
    if ( ( prevUv.x >= 0.0f ) && ( prevUv.x < 1.0f ) && ( prevUv.y >= 0.0f ) && ( prevUv.y < 1.0f ) )
    {
      // 2x2 bilinear footprint in previous-frame pixel space
      float2 prevPos = prevUv * dims - 0.5f;
      int2   basePx  = int2(floor(prevPos));
      float2 fracPos = prevPos - float2(basePx);

      float4 sumGi      = float4(0.0f);
      float2 sumMoments = float2(0.0f);
      float  sumHist    = 0.0f;
      float  sumW       = 0.0f;

      int maxX = int(p._Width)  - 1;
      int maxY = int(p._Height) - 1;

      [unroll]
      for ( int dy = 0; dy <= 1; ++dy )
      {
        int py = basePx.y + dy;
        if ( ( py < 0 ) || ( py > maxY ) )
          continue;
        float wy = ( dy == 0 ) ? ( 1.0f - fracPos.y ) : fracPos.y;

        [unroll]
        for ( int dx = 0; dx <= 1; ++dx )
        {
          int px = basePx.x + dx;
          if ( ( px < 0 ) || ( px > maxX ) )
            continue;
          float wx = ( dx == 0 ) ? ( 1.0f - fracPos.x ) : fracPos.x;

          uint   tapIdx  = uint(py) * p._Width + uint(px);
          float4 tapNZ   = p._PrevNormalViewZIn[tapIdx];
          float  tapHist = p._PrevHistoryVarIn[tapIdx].x;

          bool normalOk = ( dot(curN, tapNZ.xyz) > 0.90f );
          bool depthOk  = ( tapNZ.w > 1e-5f ) && ( abs(curZ - tapNZ.w) <= max(curZ * 0.05f, 0.03f) );
          if ( normalOk && depthOk && ( tapHist > 0.5f ) )
          {
            float w = max(wx * wy, 1e-4f);
            sumGi      += p._PrevGiIn[tapIdx] * w;
            sumMoments += p._PrevMomentsIn[tapIdx] * w;
            sumHist    += tapHist * w;
            sumW       += w;
          }
        }
      }

      if ( sumW > 1e-4f )
      {
        float  invW        = 1.0f / sumW;
        float4 prevGi      = sumGi * invW;
        float2 prevMoments = sumMoments * invW;
        float  prevHist    = sumHist * invW;

        histLen = min(prevHist + 1.0f, 48.0f);
        float alphaColor   = max(1.0f / histLen, 0.025f);
        float alphaMoments = max(1.0f / histLen, 0.15f);

        outGi      = lerp(prevGi, rawGi, alphaColor);
        outMoments = lerp(prevMoments, rawMoments, alphaMoments);
      }
    }
  }

  float variance = max(outMoments.y - outMoments.x * outMoments.x, 0.0f);

  p._CurGiOut[pixelIdx]         = outGi;
  p._CurHistoryVarOut[pixelIdx] = float2(histLen, variance);
  p._CurMomentsOut[pixelIdx]    = outMoments;
}
