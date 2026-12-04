#version 450

layout(local_size_x = 16, local_size_y = 16) in;

layout(rgba32f, binding = 0) uniform readonly  image2D u_SpatialDyDxImage;
layout(rgba32f, binding = 1) uniform readonly  image2D u_SpatialDzImage;
layout(rgba16f, binding = 2) uniform writeonly image2D u_DisplacementImage;
layout(rgba16f, binding = 3) uniform writeonly image2D u_NormalFoamImage;

uniform int   u_N          = 128;
uniform float u_PatchSize  = 64.0;
uniform float u_Choppiness = 1.1;

vec3 LoadDisplacement( ivec2 iCoord )
{
  ivec2 wrapped = ivec2(( iCoord.x % u_N + u_N ) % u_N, ( iCoord.y % u_N + u_N ) % u_N);
  float signFlip = ( 0 == ( ( wrapped.x + wrapped.y ) & 1 ) ) ? 1.0 : -1.0;
  float invN = 1.0 / float(u_N);

  vec4 dyDx = imageLoad(u_SpatialDyDxImage, wrapped);
  vec4 dz   = imageLoad(u_SpatialDzImage, wrapped);

  float dispY = dyDx.x * signFlip * invN;
  float dispX = dyDx.z * signFlip * invN;
  float dispZ = dz.x   * signFlip * invN;
  return vec3(dispX, dispY, dispZ);
}

void main()
{
  ivec2 coord = ivec2(gl_GlobalInvocationID.xy);
  if ( ( coord.x >= u_N ) || ( coord.y >= u_N ) )
    return;

  vec3 dC = LoadDisplacement(coord);
  vec3 dL = LoadDisplacement(coord + ivec2(-1,  0));
  vec3 dR = LoadDisplacement(coord + ivec2( 1,  0));
  vec3 dD = LoadDisplacement(coord + ivec2( 0, -1));
  vec3 dU = LoadDisplacement(coord + ivec2( 0,  1));

  float cellSize = max(u_PatchSize / float(u_N), 1e-4);
  float invTwoCell = 1.0 / ( 2.0 * cellSize );

  vec3 d_dx = ( dR - dL ) * invTwoCell;
  vec3 d_dz = ( dU - dD ) * invTwoCell;

  // Tangent vectors on displaced surface:
  // T_x = (1 + lambda * dDx/dx, dDy/dx, lambda * dDz/dx)
  // T_z = (lambda * dDx/dz, dDy/dz, 1 + lambda * dDz/dz)
  vec3 tangentX = vec3(1.0 + u_Choppiness * d_dx.x, d_dx.y, u_Choppiness * d_dx.z);
  vec3 tangentZ = vec3(u_Choppiness * d_dz.x, d_dz.y, 1.0 + u_Choppiness * d_dz.z);
  vec3 normal = normalize(cross(tangentZ, tangentX));
  if ( normal.y < 0.0 )
    normal = -normal;

  // Jacobian determinant for crest folding / whitecap foam
  float jxx = 1.0 + u_Choppiness * d_dx.x;
  float jzz = 1.0 + u_Choppiness * d_dz.z;
  float jxz = u_Choppiness * d_dz.x;
  float jzx = u_Choppiness * d_dx.z;
  float jacobian = jxx * jzz - jxz * jzx;

  imageStore(u_DisplacementImage, coord, vec4(dC, jacobian));
  imageStore(u_NormalFoamImage, coord, vec4(normal, jacobian));
}
