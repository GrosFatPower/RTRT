#version 450

layout(local_size_x = 16, local_size_y = 16) in;

layout(rgba32f, binding = 0) uniform readonly  image2D u_TwiddleImage;
layout(rgba32f, binding = 1) uniform readonly  image2D u_InputImage;
layout(rgba32f, binding = 2) uniform writeonly image2D u_OutputImage;

uniform int u_N         = 128;
uniform int u_Stage     = 0;
uniform int u_Direction = 0; // 0 = horizontal, 1 = vertical

vec2 ComplexMul( vec2 a, vec2 b )
{
  return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}

void main()
{
  ivec2 coord = ivec2(gl_GlobalInvocationID.xy);
  if ( ( coord.x >= u_N ) || ( coord.y >= u_N ) )
    return;

  int axisIdx = ( 0 == u_Direction ) ? coord.x : coord.y;
  vec4 twiddle = imageLoad(u_TwiddleImage, ivec2(u_Stage, axisIdx));
  vec2 w = twiddle.xy;
  int idxA = int(twiddle.z + 0.5);
  int idxB = int(twiddle.w + 0.5);

  ivec2 coordA = ( 0 == u_Direction ) ? ivec2(idxA, coord.y) : ivec2(coord.x, idxA);
  ivec2 coordB = ( 0 == u_Direction ) ? ivec2(idxB, coord.y) : ivec2(coord.x, idxB);

  vec4 p = imageLoad(u_InputImage, coordA);
  vec4 q = imageLoad(u_InputImage, coordB);

  vec2 res0 = p.xy + ComplexMul(w, q.xy);
  vec2 res1 = p.zw + ComplexMul(w, q.zw);

  imageStore(u_OutputImage, coord, vec4(res0, res1));
}
