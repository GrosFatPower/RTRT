#version 410 core

layout(location = 0) in vec2 a_GridUV;

uniform mat4  u_View;
uniform mat4  u_Proj;
uniform vec3  u_CameraPos;

uniform vec3  u_WaterCenter;
uniform vec2  u_WaterSize;
uniform float u_WaterLevel;

uniform sampler2D u_Displacement0;
uniform sampler2D u_Displacement1;
uniform float u_PatchSize0;
uniform float u_PatchSize1;
uniform float u_Choppiness;

out vec3  fragWorldPos;
out vec3  fragUndisplacedPos;
out vec2  fragUV0;
out vec2  fragUV1;
out float fragWaveHeight;

void main()
{
  vec2 worldXZ = u_WaterCenter.xz + ( a_GridUV - vec2(0.5) ) * u_WaterSize;
  float baseY = u_WaterCenter.y + u_WaterLevel;
  vec3 undisplaced = vec3(worldXZ.x, baseY, worldXZ.y);

  vec2 uv0 = worldXZ / max(u_PatchSize0, 1.0);
  vec2 uv1 = worldXZ / max(u_PatchSize1, 1.0);

  float distToCam = length(undisplaced - u_CameraPos);
  float detailFade = 1.0 - smoothstep(45.0, 280.0, distToCam);
  float farFade = 1.0 - smoothstep(250.0, 900.0, distToCam);

  vec3 disp0 = textureLod(u_Displacement0, uv0, 0.0).xyz;
  vec3 disp1 = textureLod(u_Displacement1, uv1, 0.0).xyz * detailFade;
  vec3 totalDisp = ( disp0 + disp1 * 0.45 ) * mix(0.25, 1.0, farFade);

  vec3 displaced = vec3(
    undisplaced.x + u_Choppiness * totalDisp.x,
    undisplaced.y + totalDisp.y,
    undisplaced.z + u_Choppiness * totalDisp.z
  );

  fragWorldPos = displaced;
  fragUndisplacedPos = undisplaced;
  fragUV0 = uv0;
  fragUV1 = uv1;
  fragWaveHeight = totalDisp.y;

  gl_Position = u_Proj * u_View * vec4(displaced, 1.0);
}
