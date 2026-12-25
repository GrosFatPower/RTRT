// Tone mapping & display color space conversion (shared by Deferred and PathTracer)

module ToneMapping;

public float3 ToneMapACES( float3 iColor )
{
  const float a = 2.51f;
  const float b = 0.03f;
  const float c = 2.43f;
  const float d = 0.59f;
  const float e = 0.14f;
  return saturate((iColor * (a * iColor + b)) / (iColor * (c * iColor + d) + e));
}

public float3 LinearToSrgb( float3 iLinear )
{
  float3 c = max(iLinear, float3(0.0f));
  float3 lo = c * 12.92f;
  float3 hi = 1.055f * pow(c, float3(1.0f / 2.4f)) - 0.055f;
  return float3(
    c.x <= 0.0031308f ? lo.x : hi.x,
    c.y <= 0.0031308f ? lo.y : hi.y,
    c.z <= 0.0031308f ? lo.z : hi.z);
}
