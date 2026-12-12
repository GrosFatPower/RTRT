// Monte Carlo sampling & PCG RNG helpers (shared by Hybrid RT and PathTracer)

module Sampling;

public uint PcgHash( uint iInput )
{
  uint state = iInput * 747796405u + 2891336453u;
  uint word  = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
  return (word >> 22u) ^ word;
}

public float RngNextFloat( inout uint ioState )
{
  ioState = PcgHash(ioState);
  return float(ioState) * (1.0f / 4294967296.0f);
}

public void BuildOrthonormalBasis( float3 iN, out float3 oT, out float3 oB )
{
  float sign = (iN.z >= 0.0f) ? 1.0f : -1.0f;
  float a    = -1.0f / (sign + iN.z);
  float b    = iN.x * iN.y * a;
  oT = float3(1.0f + sign * iN.x * iN.x * a, sign * b, -sign * iN.x);
  oB = float3(b, sign + iN.y * iN.y * a, -iN.y);
}

public float3 SampleCosineHemisphere( float2 iXi, float3 iN )
{
  float r   = sqrt(saturate(iXi.x));
  float phi = 6.28318530718f * iXi.y;
  float x   = r * cos(phi);
  float y   = r * sin(phi);
  float z   = sqrt(max(0.0f, 1.0f - iXi.x));

  float3 T, B;
  BuildOrthonormalBasis(iN, T, B);
  return normalize(T * x + B * y + iN * z);
}
