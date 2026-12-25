// Tessendorf Ocean Spectrum Initialization Compute Shader (h0(k) & h0*(-k))
// Writes RGBA32F BDA buffer: xy = h0(k), zw = conj(h0(-k)).

struct SpectrumInitPush
{
  float4 * _H0Buf;
  int      _N;
  float    _PatchSize;
  float    _WindSpeed;
  float    _WindDirX;
  float    _WindDirY;
  float    _Amplitude;
  float    _SmallWaveDamping;
  int      _Seed;
};

[[vk::push_constant]]
SpectrumInitPush gPush;

static const float kTwoPi  = 6.28318530717958647692f;
static const float kGravity = 9.81f;

uint HashU32( uint x )
{
  x ^= x >> 16u;
  x *= 0x7feb352du;
  x ^= x >> 15u;
  x *= 0x846ca68bu;
  x ^= x >> 16u;
  return x;
}

float2 GaussianRandom( int2 iCoord, int iSeed )
{
  uint h1 = HashU32(uint(iCoord.x * 1973 + iCoord.y * 9277 + iSeed * 26699 + 911));
  uint h2 = HashU32(uint(iCoord.x * 6151 + iCoord.y * 3571 + iSeed * 12553 + 1933));
  float u1 = max((float(h1 & 0x00ffffffu) + 1.0f) / 16777217.0f, 1e-6f);
  float u2 = float(h2 & 0x00ffffffu) / 16777216.0f;
  float r = sqrt(-2.0f * log(u1));
  float theta = kTwoPi * u2;
  return float2(r * cos(theta), r * sin(theta));
}

float PhillipsSpectrum( float2 iK )
{
  float kLen2 = dot(iK, iK);
  if ( kLen2 < 1e-8f )
    return 0.0f;

  float kLen = sqrt(kLen2);
  float2 kNorm = iK / kLen;
  float2 windNorm = normalize(float2(gPush._WindDirX, gPush._WindDirY));

  float windSpeed = max(gPush._WindSpeed, 0.25f);
  float L = (windSpeed * windSpeed) / kGravity;
  float kL2 = kLen2 * L * L;

  float kDotW = dot(kNorm, windNorm);
  float dirFactor = kDotW * kDotW;
  if ( kDotW < 0.0f )
    dirFactor *= 0.25f;

  float damp = exp(-kLen2 * gPush._SmallWaveDamping * gPush._SmallWaveDamping);
  float phillips = (gPush._Amplitude * 0.025f)
    * (exp(-1.0f / max(kL2, 1e-6f)) / (kLen2 * kLen2))
    * dirFactor * damp;
  return max(phillips, 0.0f);
}

float2 ComputeH0( int2 iNM )
{
  float2 k = (kTwoPi / max(gPush._PatchSize, 1.0f)) * float2(float(iNM.x), float(iNM.y));
  float p = PhillipsSpectrum(k);
  if ( p <= 0.0f )
    return float2(0.0f, 0.0f);

  float2 xi = GaussianRandom(iNM, gPush._Seed);
  return xi * sqrt(p * 0.5f);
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
  int2 negNM = -nm;
  if ( negNM.x >= halfN ) negNM.x -= gPush._N;
  if ( negNM.y >= halfN ) negNM.y -= gPush._N;

  float2 h0Pos = ComputeH0(nm);
  float2 h0Neg = ComputeH0(negNM);
  float2 h0NegConj = float2(h0Neg.x, -h0Neg.y);

  uint idx = uint(coord.y * gPush._N + coord.x);
  gPush._H0Buf[idx] = float4(h0Pos, h0NegConj);
}
