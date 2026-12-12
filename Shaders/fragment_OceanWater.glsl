#version 410 core

#include Constants.glsl
#include Lights.glsl
#include Shadows.glsl
#include Structures.glsl
#include Sampling.glsl
#include PBR.glsl
#include DeferredPBRLighting.glsl

in vec3  fragWorldPos;
in vec3  fragUndisplacedPos;
in vec2  fragUV0;
in vec2  fragUV1;
in float fragWaveHeight;

out vec4 fragColor;

uniform sampler2D u_NormalFoam0;
uniform sampler2D u_NormalFoam1;

uniform sampler2D u_EnvMap;
uniform sampler2D u_BRDFLUT;
uniform vec2      u_EnvMapRes = vec2(1.0);
uniform float     u_EnvMapRotation = 0.0;
uniform float     u_EnvMapMipCount = 1.0;
uniform int       u_EnableEnvMap = 0;
uniform int       u_EnablePBRDirectLighting = 1;
uniform float     u_DirectLightIntensity = 1.0;
uniform float     u_SpecularIBLMaxRoughness = 0.5;

uniform sampler2D u_SceneColor;
uniform sampler2D u_GDepth;
uniform sampler2D u_GPosition;
uniform mat4      u_View;
uniform mat4      u_Proj;
uniform vec2      u_Resolution = vec2(1.0);
uniform float     u_SceneColorMipCount = 1.0;
uniform int       u_EnableSSR = 0;
uniform int       u_EnableRefraction = 1;

uniform Camera    u_Camera;

// Water optical & foam uniforms
uniform float     u_Time = 0.0;
uniform vec3      u_ShallowColor = vec3(0.14, 0.48, 0.52);
uniform vec3      u_DeepColor = vec3(0.02, 0.10, 0.18);
uniform vec3      u_Absorption = vec3(0.45, 0.12, 0.08);
uniform vec3      u_ScatterColor = vec3(0.04, 0.34, 0.36);
uniform float     u_ScatterIntensity = 0.35;
uniform float     u_Roughness = 0.06;
uniform float     u_IOR = 1.333;
uniform float     u_FoamThreshold = 0.25;
uniform float     u_FoamShoreDepth = 1.20;
uniform float     u_DepthFade = 1.50;
uniform float     u_RefractionStrength = 0.35;

#include ScreenSpaceTrace.glsl

// ----------------------------------------------------------------------------
// EnvMapUV / SampleEnvMapNoSeamLod
// ----------------------------------------------------------------------------
vec2 EnvMapUV( in vec3 iDir )
{
  float theta = acos(clamp(iDir.y, -1.0, 1.0));
  float phi   = atan(iDir.z, iDir.x);
  return vec2((PI + phi) * INV_TWO_PI, theta * INV_PI) + vec2(u_EnvMapRotation, 0.0);
}

vec3 SampleEnvMapNoSeamLod( in vec3 iDir, in float iLod )
{
  vec2 uv = EnvMapUV(iDir);
  uv.x = fract(uv.x);
  float lodScale = exp2(iLod);
  vec2 texel = 1.0 / max(u_EnvMapRes * lodScale, vec2(1.0));
  uv.x = clamp(uv.x, texel.x, 1.0 - texel.x);
  uv.y = clamp(uv.y, texel.y, 1.0 - texel.y);
  return textureLod(u_EnvMap, uv, iLod).rgb;
}

// ----------------------------------------------------------------------------
// Procedural animated foam noise
// ----------------------------------------------------------------------------
float Hash21( vec2 p )
{
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}

float ValueNoise( vec2 p )
{
  vec2 i = floor(p);
  vec2 f = fract(p);
  vec2 u = f * f * ( 3.0 - 2.0 * f );
  float a = Hash21(i + vec2(0.0, 0.0));
  float b = Hash21(i + vec2(1.0, 0.0));
  float c = Hash21(i + vec2(0.0, 1.0));
  float d = Hash21(i + vec2(1.0, 1.0));
  return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float FoamNoise( vec2 iWorldXZ, float iTime )
{
  vec2 p1 = iWorldXZ * 0.45 + vec2(iTime * 0.18, -iTime * 0.12);
  vec2 p2 = iWorldXZ * 1.15 - vec2(iTime * 0.25,  iTime * 0.21);
  return 0.65 * ValueNoise(p1) + 0.35 * ValueNoise(p2);
}

// ----------------------------------------------------------------------------
// main
// ----------------------------------------------------------------------------
void main()
{
  vec2 sceneUV = gl_FragCoord.xy / max(u_Resolution, vec2(1.0));
  float sceneDepth = texture(u_GDepth, sceneUV).r;

  float waterDepth = 50.0;
  float rayDepth   = 50.0;
  vec3  scenePos   = fragWorldPos - vec3(0.0, 50.0, 0.0);
  if ( sceneDepth < 0.999999 )
  {
    scenePos = texture(u_GPosition, sceneUV).xyz;
    waterDepth = max(0.0, fragWorldPos.y - scenePos.y);
    rayDepth   = max(0.0, length(scenePos - fragWorldPos));
  }

  float distToCam = length(fragWorldPos - u_Camera._Pos);
  float detailFade = 1.0 - smoothstep(35.0, 260.0, distToCam);
  float shoreWaveFade = smoothstep(0.0, max(u_DepthFade, 0.05), waterDepth);

  vec4 nf0 = texture(u_NormalFoam0, fragUV0);
  vec4 nf1 = texture(u_NormalFoam1, fragUV1);

  vec3 n0 = normalize(nf0.xyz);
  vec3 n1 = normalize(nf1.xyz);
  // Combine macro and detail normals in tangent-like XZ slope space
  vec3 combinedN = normalize(vec3(
    n0.x + n1.x * 0.55 * detailFade,
    max(0.05, n0.y * n1.y),
    n0.z + n1.z * 0.55 * detailFade
  ));
  vec3 N = normalize(mix(vec3(0.0, 1.0, 0.0), combinedN, mix(0.25, 1.0, shoreWaveFade)));
  if ( !gl_FrontFacing )
    N = -N;

  vec3 V = ( 1 == u_Camera._Projection ) ? -u_Camera._Forward : normalize(u_Camera._Pos - fragWorldPos);
  float NdotV = max(dot(N, V), 0.001);

  // Schlick Fresnel for dielectric water interface
  float ior = max(u_IOR, 1.01);
  float F0 = pow(( ior - 1.0 ) / ( ior + 1.0 ), 2.0);
  float fresnel = clamp(F0 + ( 1.0 - F0 ) * pow(1.0 - NdotV, 5.0), 0.0, 1.0);

  // Refracted underwater scene color with Beer-Lambert absorption
  vec2 refractUV = sceneUV;
  if ( u_EnableRefraction != 0 )
  {
    vec2 offset = N.xz * u_RefractionStrength * clamp(waterDepth / 2.5, 0.0, 1.0) * 0.045;
    vec2 candidateUV = clamp(sceneUV + offset, vec2(0.001), vec2(0.999));
    float candidateDepth = texture(u_GDepth, candidateUV).r;
    if ( ( candidateDepth >= 0.999999 ) || ( texture(u_GPosition, candidateUV).y <= fragWorldPos.y + 0.05 ) )
    {
      refractUV = candidateUV;
      if ( candidateDepth < 0.999999 )
      {
        vec3 refractedScenePos = texture(u_GPosition, refractUV).xyz;
        rayDepth = max(0.0, length(refractedScenePos - fragWorldPos));
      }
    }
  }

  vec3 underColor = textureLod(u_SceneColor, refractUV, 0.0).rgb;
  vec3 transmittance = exp(-max(u_Absorption, vec3(0.001)) * rayDepth);
  vec3 waterBodyColor = mix(u_DeepColor, u_ShallowColor, exp(-waterDepth * 0.22));
  vec3 refractedColor = mix(waterBodyColor, underColor * mix(vec3(1.0), u_ShallowColor + vec3(0.5), 0.25), transmittance);

  // Sky / IBL Reflection
  float roughness = clamp(u_Roughness + ( 1.0 - detailFade ) * 0.04, 0.015, 0.65);
  vec3 R = reflect(-V, N);
  R.y = max(R.y, 0.01);
  R = normalize(R);

  vec3 envReflection = mix(u_DeepColor * 1.4, vec3(0.55, 0.72, 0.88), clamp(R.y * 1.5, 0.0, 1.0));
  vec3 envAmbient = vec3(0.18, 0.24, 0.30);
  if ( u_EnableEnvMap > 0 )
  {
    float envLod = roughness * max(u_EnvMapMipCount - 1.0, 0.0);
    envReflection = SampleEnvMapNoSeamLod(R, envLod);
    envAmbient = SampleEnvMapNoSeamLod(N, max(u_EnvMapMipCount - 1.0, 0.0));
  }

  // Optional screen-space reflection over IBL (smooth distance fade, above-water hits only)
  float ssrDistFade = 1.0 - smoothstep(140.0, 220.0, distToCam);
  if ( ( u_EnableSSR != 0 ) && ( ssrDistFade > 0.001 ) )
  {
    ScreenTraceResult ssrHit = TraceOpaqueScreenSpace(fragWorldPos, R, 60.0, 32, 1.5, 1.5, 0.45);
    if ( ( SCREEN_TRACE_HIT == ssrHit._Status ) && ( ssrHit._ScenePos.y > fragWorldPos.y + 0.05 ) )
    {
      vec2 edgeDist = min(ssrHit._UV, 1.0 - ssrHit._UV);
      float edgeFade = clamp(min(edgeDist.x, edgeDist.y) / 0.12, 0.0, 1.0);
      float ssrWeight = ssrDistFade * edgeFade * ssrHit._Confidence * ( 1.0 - smoothstep(0.35, 0.65, roughness) );
      vec3 ssrColor = textureLod(u_SceneColor, ssrHit._UV, roughness * 2.0).rgb;
      envReflection = mix(envReflection, ssrColor, ssrWeight);
    }
  }

  // Direct sun/light specular & wave-crest subsurface scattering
  PBRSurface waterSurface = MakePBRSurface(waterBodyColor, roughness, 0.0, 0.5);
  waterSurface._F0 = vec3(F0);

  vec3 directSpecular = vec3(0.0);
  vec3 subsurface = vec3(0.0);
  vec3 foamLight = envAmbient * 0.85;

  for ( int i = 0; i < u_NbLights; ++i )
  {
    vec3 L;
    if ( u_Lights[i]._Type == DISTANT_LIGHT )
      L = normalize(u_Lights[i]._Pos);
    else
      L = normalize(u_Lights[i]._Pos - fragWorldPos);

    bool hasShadow = false;
    vec3 shadowL = L;
    bool hasLightSample = GetDeferredLightCenterDirection(u_Lights[i], fragWorldPos, shadowL);
    float visibility = ComputeShadowForLight(i, int(u_Lights[i]._Type), fragWorldPos, N, shadowL, hasShadow);

    if ( hasLightSample )
    {
      vec3 lightDiffuse;
      vec3 lightSpecular;
      EvaluateDeferredPBRLight(waterSurface, fragWorldPos, N, V, u_Lights[i], u_DirectLightIntensity, lightDiffuse, lightSpecular);
      directSpecular += lightSpecular * visibility;
    }

    vec3 radiance = u_Lights[i]._Emission * visibility * u_DirectLightIntensity;
    float NdotL = max(dot(N, L), 0.0);
    foamLight += radiance * NdotL * INV_PI;

    // Backlit wave-crest subsurface scattering
    if ( u_ScatterIntensity > 0.001 )
    {
      vec3 scatterDir = normalize(L + N * 0.35);
      float viewScatter = pow(clamp(dot(V, -scatterDir), 0.0, 1.0), 4.0);
      float crestMask = clamp(fragWaveHeight * 0.85 + 0.30, 0.0, 1.0) * shoreWaveFade;
      subsurface += u_ScatterColor * radiance * viewScatter * crestMask * u_ScatterIntensity * 0.45;
    }
  }

  vec3 waterColor = mix(refractedColor + subsurface, envReflection, fresnel) + directSpecular;

  // Whitecap (Jacobian crest folding) + Shoreline foam
  float jacobian = min(nf0.a, 0.65 * nf0.a + 0.35 * nf1.a);
  float fNoise = FoamNoise(fragUndisplacedPos.xz, u_Time);
  float crestFoam = ( 1.0 - smoothstep(u_FoamThreshold - 0.38, u_FoamThreshold, jacobian) ) * smoothstep(0.25, 0.75, fNoise) * shoreWaveFade;

  float shoreBand = 1.0 - smoothstep(0.0, max(u_FoamShoreDepth, 0.05), waterDepth);
  float shoreRipple = 0.5 + 0.5 * sin(waterDepth * 5.5 - u_Time * 2.4 + fNoise * 3.0);
  float shoreFoam = shoreBand * smoothstep(0.22, 0.72, fNoise * 0.75 + shoreRipple * 0.35);

  float foam = clamp(max(crestFoam, shoreFoam), 0.0, 1.0);
  vec3 foamColor = vec3(0.92, 0.95, 0.98) * max(foamLight, vec3(0.15));

  vec3 finalColor = mix(waterColor, foamColor, foam);

  // Soft alpha feather at shoreline intersection
  float edgeAlpha = smoothstep(0.0, 0.12, waterDepth);
  fragColor = vec4(finalColor * edgeAlpha, edgeAlpha);
}
