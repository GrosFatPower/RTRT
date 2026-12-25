// Sky Atmosphere Pass 5: Dynamic SkyLight Equirectangular Bake (256x128 RGBA16F)
// Samples the Sky-View LUT (excluding raw sun disk to avoid double-counting with DistantLight NEE)
// into a packed RGBA16F buffer for mipmap generation and writes sin(theta)-weighted luminance for CDF.

import SkyAtmosphereCommon;

struct SkyLightBakePush
{
  SkyAtmosphereGpuParams * _Params;
  uint2 *                  _OutRgba16f;
  float *                  _OutWeights;
  uint                     _Width;
  uint                     _Height;
};

[[vk::push_constant]]
SkyLightBakePush gPush;

static const float kBakePi = 3.14159265358979323846f;

uint PackHalf2( float iA, float iB )
{
  uint a = f32tof16(clamp(iA, 0.0f, 65000.0f));
  uint b = f32tof16(clamp(iB, 0.0f, 65000.0f));
  return (a & 0xFFFFu) | ((b & 0xFFFFu) << 16u);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void CSMain( uint3 iDispatchId : SV_DispatchThreadID )
{
  if ( ( iDispatchId.x >= gPush._Width ) || ( iDispatchId.y >= gPush._Height ) )
    return;

  SkyAtmosphereGpuParams p = gPush._Params[0];

  float u = (float(iDispatchId.x) + 0.5f) / float(gPush._Width);
  float v = (float(iDispatchId.y) + 0.5f) / float(gPush._Height);

  // Inverse of PBR.slang::DirectionToEquirectUv(dir, 0.0f)
  float phi      = (u - 0.5f) * (2.0f * kBakePi);
  float theta    = v * kBakePi;
  float sinTheta = sin(theta);
  float cosTheta = cos(theta);
  float3 dir     = normalize(float3(sinTheta * cos(phi), cosTheta, sinTheta * sin(phi)));

  // Exclude raw sun disk so PathTracer NEE + EnvMap MIS never double-counts direct sun
  float3 col = EvaluateSkyRadiance(p, dir, false);
  col = min(max(col, float3(0.0f)), float3(64.0f));

  uint idx = iDispatchId.y * gPush._Width + iDispatchId.x;
  gPush._OutRgba16f[idx] = uint2(PackHalf2(col.r, col.g), PackHalf2(col.b, 1.0f));

  float lum = dot(col, float3(0.2126f, 0.7152f, 0.0722f));
  gPush._OutWeights[idx] = max(lum * sinTheta, 1e-6f);
}
