// Real-time GPU PathTracer spatial denoiser (Bilateral / Wavelet A-Trous / Edge-Aware G-Buffer Guided)

struct DenoisePush
{
  float4 * _SrcRadiance;
  float4 * _DstRadiance;
  float4 * _AlbedoAov;
  float4 * _NormalAov;    // xyz = world normal, w = primary hit distance (0 = sky)
  uint     _Width;
  uint     _Height;
  uint     _Method;       // 0 = Bilateral, 1 = Wavelet A-Trous, 2 = Edge-Aware A-Trous
  int      _StepSize;     // 1, 2, 4, ...
  float    _Param0;       // Method 0: SigmaSpatial | Method 1: Threshold | Method 2: ColorPhi
  float    _Param1;       // Method 0: SigmaRange   | Method 2: NormalPhi
  float    _Param2;       // Method 2: PositionPhi (depth + albedo guide)
  uint     _Reserved;
};

[[vk::push_constant]]
DenoisePush gPush;

float3 CompressHdr( float3 iColor )
{
  float3 c = max(iColor, float3(0.0f));
  float lum = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
  return c / (1.0f + lum);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  if ( ( iTid.x >= gPush._Width ) || ( iTid.y >= gPush._Height ) )
    return;

  const int width  = int(gPush._Width);
  const int height = int(gPush._Height);
  const int cx     = int(iTid.x);
  const int cy     = int(iTid.y);
  const uint cIdx  = uint(cy * width + cx);

  const float4 centerRad  = gPush._SrcRadiance[cIdx];
  const float3 centerCol  = centerRad.rgb;
  const float3 centerComp = CompressHdr(centerCol);
  const float4 centerNrmD = gPush._NormalAov[cIdx];
  const float3 centerNrm  = centerNrmD.xyz;
  const float  centerD    = centerNrmD.w;
  const float3 centerAlb  = gPush._AlbedoAov[cIdx].rgb;

  // Keep skybox pixels crisp in Edge-Aware mode so foreground geometry never bleeds onto sky
  if ( ( gPush._Method == 2u ) && ( centerD <= 0.0f ) )
  {
    gPush._DstRadiance[cIdx] = float4(centerCol, 1.0f);
    return;
  }

  static const float kB3[3] = { 0.375f, 0.25f, 0.0625f };
  const int step = max(gPush._StepSize, 1);

  float3 accumCol = float3(0.0f);
  float  accumW   = 0.0f;

  if ( gPush._Method == 0u )
  {
    // Method 0: 5x5 Spatial-Range Bilateral Filter
    const float invSpatial2 = 0.5f / max(gPush._Param0 * gPush._Param0, 1e-4f);
    const float invRange2   = 0.5f / max(gPush._Param1 * gPush._Param1, 1e-4f);

    for ( int dy = -2; dy <= 2; ++dy )
    {
      int py = clamp(cy + dy, 0, height - 1);
      for ( int dx = -2; dx <= 2; ++dx )
      {
        int px = clamp(cx + dx, 0, width - 1);
        uint nIdx = uint(py * width + px);

        float3 nCol  = gPush._SrcRadiance[nIdx].rgb;
        float3 diffC = CompressHdr(nCol) - centerComp;
        float dist2  = float(dx * dx + dy * dy);
        float w = exp(-dist2 * invSpatial2) * exp(-dot(diffC, diffC) * invRange2);

        accumCol += nCol * w;
        accumW   += w;
      }
    }
  }
  else if ( gPush._Method == 1u )
  {
    // Method 1: Wavelet A-Trous Filter
    const float invThresh2 = 0.25f / max(gPush._Param0 * gPush._Param0, 1e-4f);

    for ( int dy = -2; dy <= 2; ++dy )
    {
      int py = clamp(cy + dy * step, 0, height - 1);
      float wy = kB3[abs(dy)];
      for ( int dx = -2; dx <= 2; ++dx )
      {
        int px = clamp(cx + dx * step, 0, width - 1);
        uint nIdx = uint(py * width + px);

        float3 nCol  = gPush._SrcRadiance[nIdx].rgb;
        float3 diffC = CompressHdr(nCol) - centerComp;
        float wC     = exp(-dot(diffC, diffC) * invThresh2);
        float w      = wy * kB3[abs(dx)] * wC;

        accumCol += nCol * w;
        accumW   += w;
      }
    }
  }
  else
  {
    // Method 2: Edge-Aware G-Buffer Guided A-Trous Filter (Radiance + Normal + Depth/Albedo)
    const float invColorPhi2 = 0.5f / max(gPush._Param0 * gPush._Param0, 1e-4f);
    const float invNormPhi2  = 1.0f / max(gPush._Param1 * gPush._Param1, 1e-4f);
    const float invPosPhi2   = 1.0f / max(gPush._Param2 * gPush._Param2, 1e-4f);
    const float invDepthBase = 1.0f / max(centerD, 0.25f);

    for ( int dy = -2; dy <= 2; ++dy )
    {
      int py = clamp(cy + dy * step, 0, height - 1);
      float wy = kB3[abs(dy)];
      for ( int dx = -2; dx <= 2; ++dx )
      {
        int px = clamp(cx + dx * step, 0, width - 1);
        uint nIdx = uint(py * width + px);

        float4 nNrmD = gPush._NormalAov[nIdx];
        if ( nNrmD.w <= 0.0f )
          continue;

        float3 nCol  = gPush._SrcRadiance[nIdx].rgb;
        float3 diffC = CompressHdr(nCol) - centerComp;
        float  wC    = exp(-dot(diffC, diffC) * invColorPhi2);

        float3 diffN = nNrmD.xyz - centerNrm;
        float  wN    = exp(-dot(diffN, diffN) * invNormPhi2);

        float  relD  = (nNrmD.w - centerD) * invDepthBase;
        float3 diffA = gPush._AlbedoAov[nIdx].rgb - centerAlb;
        float  wP    = exp(-(relD * relD * 16.0f + dot(diffA, diffA) * 4.0f) * invPosPhi2);

        float w = wy * kB3[abs(dx)] * wC * wN * wP;
        accumCol += nCol * w;
        accumW   += w;
      }
    }
  }

  float3 outCol = ( accumW > 1e-6f ) ? ( accumCol / accumW ) : centerCol;
  gPush._DstRadiance[cIdx] = float4(outCol, 1.0f);
}
