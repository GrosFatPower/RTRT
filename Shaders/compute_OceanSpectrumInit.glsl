#version 450

layout(local_size_x = 16, local_size_y = 16) in;

layout(rgba32f, binding = 0) uniform writeonly image2D u_H0Image;

uniform int   u_N               = 128;
uniform float u_PatchSize       = 64.0;
uniform float u_WindSpeed       = 12.0;
uniform vec2  u_WindDir         = vec2(0.819152, 0.573576);
uniform float u_Amplitude       = 0.35;
uniform float u_SmallWaveDamping = 0.05;
uniform int   u_Seed            = 1337;

const float PI      = 3.14159265358979323846;
const float TWO_PI  = 6.28318530717958647692;
const float GRAVITY = 9.81;

uint HashU32( uint x )
{
  x ^= x >> 16;
  x *= 0x7feb352du;
  x ^= x >> 15;
  x *= 0x846ca68bu;
  x ^= x >> 16;
  return x;
}

vec2 GaussianRandom( ivec2 iCoord, int iSeed )
{
  uint h1 = HashU32(uint(iCoord.x * 1973 + iCoord.y * 9277 + iSeed * 26699 + 911));
  uint h2 = HashU32(uint(iCoord.x * 6151 + iCoord.y * 3571 + iSeed * 12553 + 1933));
  float u1 = max(( float(h1 & 0x00ffffffu) + 1.0 ) / 16777217.0, 1e-6);
  float u2 = float(h2 & 0x00ffffffu) / 16777216.0;
  float r = sqrt(-2.0 * log(u1));
  float theta = TWO_PI * u2;
  return vec2(r * cos(theta), r * sin(theta));
}

float PhillipsSpectrum( vec2 iK )
{
  float kLen2 = dot(iK, iK);
  if ( kLen2 < 1e-8 )
    return 0.0;

  float kLen = sqrt(kLen2);
  vec2 kNorm = iK / kLen;
  vec2 windNorm = normalize(u_WindDir);

  float windSpeed = max(u_WindSpeed, 0.25);
  float L = ( windSpeed * windSpeed ) / GRAVITY;
  float kL2 = kLen2 * L * L;

  float kDotW = dot(kNorm, windNorm);
  float dirFactor = kDotW * kDotW;
  // Slightly suppress waves traveling opposite to the wind
  if ( kDotW < 0.0 )
    dirFactor *= 0.25;

  float damping = exp(-kLen2 * u_SmallWaveDamping * u_SmallWaveDamping);
  float phillips = ( u_Amplitude * 0.025 ) * ( exp(-1.0 / max(kL2, 1e-6)) / ( kLen2 * kLen2 ) ) * dirFactor * damping;
  return max(phillips, 0.0);
}

vec2 ComputeH0( ivec2 iNM )
{
  vec2 k = ( TWO_PI / max(u_PatchSize, 1.0) ) * vec2(float(iNM.x), float(iNM.y));
  float p = PhillipsSpectrum(k);
  if ( p <= 0.0 )
    return vec2(0.0);

  vec2 xi = GaussianRandom(iNM, u_Seed);
  return xi * sqrt(p * 0.5);
}

void main()
{
  ivec2 coord = ivec2(gl_GlobalInvocationID.xy);
  if ( ( coord.x >= u_N ) || ( coord.y >= u_N ) )
    return;

  int halfN = u_N / 2;
  ivec2 nm = coord - ivec2(halfN);
  ivec2 negNM = -nm;
  if ( negNM.x >= halfN ) negNM.x -= u_N;
  if ( negNM.y >= halfN ) negNM.y -= u_N;

  vec2 h0Pos = ComputeH0(nm);
  vec2 h0Neg = ComputeH0(negNM);
  vec2 h0NegConj = vec2(h0Neg.x, -h0Neg.y);

  imageStore(u_H0Image, coord, vec4(h0Pos, h0NegConj));
}
