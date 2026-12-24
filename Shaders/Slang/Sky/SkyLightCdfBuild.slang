// Sky Atmosphere Pass 6: Dynamic SkyLight 2D Inclusive CDF Build (256x128 R32F)
// Produces the exact flat inclusive 2D prefix sum expected by PathTraceCompute.slang::SampleEnvMapCdf.

struct SkyLightCdfPush
{
  float * _Weights;
  float * _RowPrefix;
  float * _RowTotals;
  float * _OutCdf;
  uint    _Width;
  uint    _Height;
};

[[vk::push_constant]]
SkyLightCdfPush gPush;

// Pass A: Inclusive prefix sum along each row (1 thread per row, W=256)
[shader("compute")]
[numthreads(64, 1, 1)]
void CSRowPrefixSum( uint3 iDispatchId : SV_DispatchThreadID )
{
  uint y = iDispatchId.x;
  if ( y >= gPush._Height )
    return;

  uint rowBase = y * gPush._Width;
  float accum = 0.0f;
  for ( uint x = 0u; x < gPush._Width; ++x )
  {
    accum += gPush._Weights[rowBase + x];
    gPush._RowPrefix[rowBase + x] = accum;
  }
  gPush._RowTotals[y] = accum;
}

// Pass B: Add exclusive sum of previous row totals to every texel (2D dispatch)
[shader("compute")]
[numthreads(8, 8, 1)]
void CSFinalizeCdf( uint3 iDispatchId : SV_DispatchThreadID )
{
  if ( ( iDispatchId.x >= gPush._Width ) || ( iDispatchId.y >= gPush._Height ) )
    return;

  float prevRowsSum = 0.0f;
  for ( uint py = 0u; py < iDispatchId.y; ++py )
    prevRowsSum += gPush._RowTotals[py];

  uint idx = iDispatchId.y * gPush._Width + iDispatchId.x;
  gPush._OutCdf[idx] = prevRowsSum + gPush._RowPrefix[idx];
}
