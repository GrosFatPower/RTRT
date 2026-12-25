// Tessendorf Ocean Spectrum Time Evolution Compute Shader
// Evaluates h(k, t) with deep-water dispersion omega(k) = sqrt(g * |k|)
// and packs horizontal choppiness spectra (Dy, Dx) and (Dz, 0).

struct SpectrumTimePush
{
  float4 * _H0Buf;
  float4 * _SpectrumDyDxBuf;
  float4 * _SpectrumDzBuf;
  int      _N;
  float    _PatchSize;
  float    _Time;
  uint     _Pad0;
};

[[vk::push_constant]]
SpectrumTimePush gPush;

static const float kTwoPi   = 6.28318530717958647692f;
static const float kGravity = 9.81f;

float2 ComplexMul( float2 a, float2 b )
{
  return float2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}

[shader("compute")]
[numthreads(16, 16, 1)]
void CSMain( uint3 iDispatchId : SV_DispatchThreadID )
{
  int2 coord = int2(iDispatchId.xy);
  if ( ( coord.x >= gPush._N ) || ( coord.y >= gPush._N ) )
    return;

  int halfN = gPush._N / 2;
  int2 nm = coord - int2(halfN, halfN);
  float2 k = (kTwoPi / max(gPush._PatchSize, 1.0f)) * float2(float(nm.x), float(nm.y));
  float kLen = length(k);

  uint idx = uint(coord.y * gPush._N + coord.x);
  float4 h0Data = gPush._H0Buf[idx];
  float2 h0Pos = h0Data.xy;
  float2 h0NegConj = h0Data.zw;

  float omega = sqrt(kGravity * kLen);
  float phase = omega * gPush._Time;
  float c = cos(phase);
  float s = sin(phase);

  float2 expPos = float2(c,  s);
  float2 expNeg = float2(c, -s);

  float2 hT = ComplexMul(h0Pos, expPos) + ComplexMul(h0NegConj, expNeg);

  // Horizontal choppiness displacement spectra: D(k,t) = -i * (k / |k|) * h(k,t)
  float2 dx = float2(0.0f, 0.0f);
  float2 dz = float2(0.0f, 0.0f);
  if ( kLen > 1e-6f )
  {
    float2 kNorm = k / kLen;
    float2 minusI_hT = float2(hT.y, -hT.x);
    dx = minusI_hT * kNorm.x;
    dz = minusI_hT * kNorm.y;
  }

  gPush._SpectrumDyDxBuf[idx] = float4(hT, dx);
  gPush._SpectrumDzBuf[idx]   = float4(dz, 0.0f, 0.0f);
}
