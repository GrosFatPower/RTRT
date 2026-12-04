#version 450

layout(local_size_x = 16, local_size_y = 16) in;

layout(rgba32f, binding = 0) uniform readonly  image2D u_H0Image;
layout(rgba32f, binding = 1) uniform writeonly image2D u_SpectrumDyDxImage;
layout(rgba32f, binding = 2) uniform writeonly image2D u_SpectrumDzImage;

uniform int   u_N         = 128;
uniform float u_PatchSize = 64.0;
uniform float u_Time      = 0.0;

const float TWO_PI  = 6.28318530717958647692;
const float GRAVITY = 9.81;

vec2 ComplexMul( vec2 a, vec2 b )
{
  return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}

void main()
{
  ivec2 coord = ivec2(gl_GlobalInvocationID.xy);
  if ( ( coord.x >= u_N ) || ( coord.y >= u_N ) )
    return;

  int halfN = u_N / 2;
  ivec2 nm = coord - ivec2(halfN);
  vec2 k = ( TWO_PI / max(u_PatchSize, 1.0) ) * vec2(float(nm.x), float(nm.y));
  float kLen = length(k);

  vec4 h0Data = imageLoad(u_H0Image, coord);
  vec2 h0Pos = h0Data.xy;
  vec2 h0NegConj = h0Data.zw;

  float omega = sqrt(GRAVITY * kLen);
  float phase = omega * u_Time;
  float c = cos(phase);
  float s = sin(phase);

  vec2 expPos = vec2(c,  s);
  vec2 expNeg = vec2(c, -s);

  vec2 hT = ComplexMul(h0Pos, expPos) + ComplexMul(h0NegConj, expNeg);

  // Horizontal choppiness displacement spectra: D(k,t) = -i * (k / |k|) * h(k,t)
  // Multiplying complex (a + ib) by (-i) gives (b - ia)
  vec2 dx = vec2(0.0);
  vec2 dz = vec2(0.0);
  if ( kLen > 1e-6 )
  {
    vec2 kNorm = k / kLen;
    vec2 minusI_hT = vec2(hT.y, -hT.x);
    dx = minusI_hT * kNorm.x;
    dz = minusI_hT * kNorm.y;
  }

  imageStore(u_SpectrumDyDxImage, coord, vec4(hT, dx));
  imageStore(u_SpectrumDzImage, coord, vec4(dz, 0.0, 0.0));
}
