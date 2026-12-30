// Core PBR & G-Buffer math helpers (shared by Deferred and PathTracer Slang shaders)

module PBR;

import GpuScene;

public static const float kPi = 3.14159265359f;

// IEC 61966-2-1 sRGB -> Linear decode for 8-bit baseColor & emission textures (matches Shaders/Material.glsl)
public float3 SrgbToLinear( float3 iSrgb )
{
  float3 c  = saturate(iSrgb);
  float3 lo = c / 12.92f;
  float3 hi = pow((c + 0.055f) / 1.055f, float3(2.4f));
  return float3(
    c.x <= 0.04045f ? lo.x : hi.x,
    c.y <= 0.04045f ? lo.y : hi.y,
    c.z <= 0.04045f ? lo.z : hi.z);
}

// Perturb world-space normal using a tangent-space normal map sample [0, 1] and an explicit TBN
public float3 PerturbNormalTBN( float3 iNormal, float3 iTangent, float3 iBitangent, float3 iMapNormal01 )
{
  float3 mapN = iMapNormal01 * 2.0f - 1.0f;
  float  mLen = length(mapN);
  if ( mLen < 1e-5f )
    return iNormal;
  mapN /= mLen;
  return normalize(iTangent * mapN.x + iBitangent * mapN.y + iNormal * mapN.z);
}

// Mikkelsen-style screen-space derivative cotangent frame for rasterized GBuffer / Forward passes
public float3 PerturbNormalScreenSpace( float3 iNormal, float3 iWorldPos, float2 iUv, float3 iMapNormal01 )
{
  float3 dp1  = ddx(iWorldPos);
  float3 dp2  = ddy(iWorldPos);
  float2 duv1 = ddx(iUv);
  float2 duv2 = ddy(iUv);

  float3 dp2perp = cross(dp2, iNormal);
  float3 dp1perp = cross(iNormal, dp1);
  float3 T       = dp2perp * duv1.x + dp1perp * duv2.x;
  float3 B       = dp2perp * duv1.y + dp1perp * duv2.y;

  float invmax = rsqrt(max(dot(T, T), dot(B, B)));
  if ( !isfinite(invmax) )
    return iNormal;

  return PerturbNormalTBN(iNormal, T * invmax, B * invmax, iMapNormal01);
}

public float DistributionGGX( float iNdotH, float iRoughness )
{
  float a  = iRoughness * iRoughness;
  float a2 = a * a;
  float denom = (iNdotH * iNdotH) * (a2 - 1.0f) + 1.0f;
  return a2 / max(kPi * denom * denom, 1e-6f);
}

public float GeometrySchlickGGX( float iNdotV, float iRoughness )
{
  float r = iRoughness + 1.0f;
  float k = (r * r) * 0.125f;
  return iNdotV / max(iNdotV * (1.0f - k) + k, 1e-6f);
}

public float GeometrySmith( float iNdotV, float iNdotL, float iRoughness )
{
  return GeometrySchlickGGX(iNdotV, iRoughness) * GeometrySchlickGGX(iNdotL, iRoughness);
}

public float3 FresnelSchlick( float iCosTheta, float3 iF0 )
{
  return iF0 + (1.0f - iF0) * pow(saturate(1.0f - iCosTheta), 5.0f);
}

// Roughness-attenuated Fresnel for environment IBL & hybrid reflections (prevents mirror-like grazing edges on matte surfaces)
public float3 FresnelSchlickRoughness( float iCosTheta, float3 iF0, float iRoughness )
{
  return iF0 + (max(float3(1.0f - iRoughness), iF0) - iF0) * pow(saturate(1.0f - iCosTheta), 5.0f);
}

// Analytical split-sum environment BRDF approximation (Lazarov 2013 / UE4)
// Returns (scale, bias) so caller can compute both single-scattering and Kulla-Conty multi-scattering.
public float2 EnvBRDFApproxAB( float iRoughness, float iNdotV )
{
  const float4 c0 = float4(-1.0f, -0.0275f, -0.572f,  0.022f);
  const float4 c1 = float4( 1.0f,  0.0425f,  1.04f,  -0.04f);
  float4 r    = iRoughness * c0 + c1;
  float  a004 = min(r.x * r.x, exp2(-9.28f * iNdotV)) * r.x + r.y;
  return saturate(float2(-1.04f, 1.04f) * a004 + r.zw);
}

public float3 EnvBRDFApprox( float3 iF0, float iRoughness, float iNdotV )
{
  float2 ab  = EnvBRDFApproxAB(iRoughness, iNdotV);
  float3 F90 = saturate(50.0f * iF0);
  return saturate(iF0 * ab.x + F90 * ab.y);
}

// Specular micro-occlusion approximation (Lagarde & de Rousiers 2014)
public float ComputeSpecularOcclusion( float iNdotV, float iAo, float iRoughness )
{
  return saturate(pow(max(iNdotV + iAo, 1e-4f), exp2(-16.0f * iRoughness - 1.0f)) - 1.0f + iAo);
}

public float3 EvaluateDirectPBR(
  float3 iAlbedo,
  float  iMetallic,
  float  iRoughness,
  float3 iNormal,
  float3 iViewDir,
  float3 iLightDir,
  float3 iRadiance )
{
  float NdotL = max(dot(iNormal, iLightDir), 0.0f);
  if ( NdotL <= 0.0f )
    return float3(0.0f);

  float NdotV = max(dot(iNormal, iViewDir), 1e-4f);
  float3 H    = normalize(iViewDir + iLightDir);
  float NdotH = max(dot(iNormal, H), 0.0f);
  float HdotV = max(dot(H, iViewDir), 0.0f);

  float rough = clamp(iRoughness, 0.045f, 1.0f);
  float3 F0   = lerp(float3(0.04f), iAlbedo, iMetallic);

  float  D = DistributionGGX(NdotH, rough);
  float  G = GeometrySmith(NdotV, NdotL, rough);
  float3 F = FresnelSchlick(HdotV, F0);

  float3 specular = (D * G * F) / max(4.0f * NdotV * NdotL, 1e-5f);
  float3 kD = (float3(1.0f) - F) * (1.0f - iMetallic);
  float3 diffuse = kD * iAlbedo / kPi;

  return (diffuse + specular) * iRadiance * NdotL;
}

public float3 ReconstructWorldPosFromDepth( float2 iUv, float iDepth, float4x4 iInvViewProj )
{
  // Vulkan clip space: x,y in [-1, 1], z in [0, 1]
  float4 ndc = float4(iUv * 2.0f - 1.0f, iDepth, 1.0f);
  float4 world = mul(iInvViewProj, ndc);
  return world.xyz / max(abs(world.w), 1e-6f);
}

public float2 DirectionToEquirectUv( float3 iDir, float iRotationRad )
{
  float3 d    = normalize(iDir);
  float phi   = atan2(d.z, d.x) + iRotationRad;
  float theta = acos(clamp(d.y, -1.0f, 1.0f));
  float u     = frac(phi * (0.5f / kPi) + 0.5f);
  float v     = saturate(theta / kPi);
  return float2(u, v);
}

public void EvaluateLightSample(
  GpuLightData iLight,
  float3       iWorldPos,
  float2       iAreaUv,
  out float3   oLightDir,
  out float3   oRadiance,
  out float    oMaxShadowT,
  bool         iSampleSphereCone = false )
{
  if ( iLight._Type == 2u ) // DistantLight
  {
    float lenSq = dot(iLight._Position, iLight._Position);
    float3 baseDir = ( lenSq > 1e-8f ) ? ( iLight._Position * rsqrt(lenSq) ) : float3(0.0f, 1.0f, 0.0f);
    if ( iSampleSphereCone && ( iLight._Radius > 1e-4f ) )
    {
      float sinMax = clamp(iLight._Radius, 0.0f, 0.5f);
      float cosMax = sqrt(max(1.0f - sinMax * sinMax, 0.0f));
      float cosTheta = lerp(cosMax, 1.0f, iAreaUv.x);
      float sinTheta = sqrt(max(1.0f - cosTheta * cosTheta, 0.0f));
      float phi      = 2.0f * kPi * iAreaUv.y;
      float3 upRef   = ( abs(baseDir.y) < 0.99f ) ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
      float3 T       = normalize(cross(upRef, baseDir));
      float3 B       = cross(baseDir, T);
      oLightDir      = normalize(T * (cos(phi) * sinTheta) + B * (sin(phi) * sinTheta) + baseDir * cosTheta);
    }
    else
    {
      oLightDir = baseDir;
    }
    oRadiance   = iLight._Emission * iLight._Intensity;
    oMaxShadowT = 1e20f;
    return;
  }

  if ( iLight._Type == 0u ) // RectLight (Quad area light)
  {
    float3 ln    = cross(iLight._DirU, iLight._DirV);
    float  lnLen = length(ln);
    if ( lnLen > 1e-5f )
    {
      float3 lightPos = iLight._Position + iAreaUv.x * iLight._DirU + iAreaUv.y * iLight._DirV;
      float3 toLight  = lightPos - iWorldPos;
      float  distSq   = max(dot(toLight, toLight), 1e-4f);
      float  dist     = sqrt(distSq);
      oLightDir       = toLight / dist;
      oMaxShadowT     = max(dist - 4e-3f, 1e-4f);
      float  facing   = max(dot(ln / lnLen, -oLightDir), 0.0f);
      float  area     = ( iLight._Area > 1e-4f ) ? iLight._Area : lnLen;
      oRadiance       = iLight._Emission * iLight._Intensity * (area * facing / distSq);
      return;
    }
  }

  // SphereLight: radiance integrated over subtended solid angle (matches Shaders/DeferredPBRLighting.glsl)
  float3 toLight     = iLight._Position - iWorldPos;
  float  distSq      = max(dot(toLight, toLight), 1e-6f);
  float  dist        = sqrt(distSq);
  float  radius      = max(iLight._Radius, 0.001f);
  float  radiusSq    = radius * radius;
  float  safeDistSq  = max(distSq, radiusSq);
  float  cosThetaMax = sqrt(max(1.0f - radiusSq / safeDistSq, 0.0f));
  float  solidAngle  = 2.0f * kPi * (1.0f - cosThetaMax);
  float3 centerDir   = toLight / dist;
  oRadiance          = iLight._Emission * iLight._Intensity * solidAngle;

  if ( iSampleSphereCone && ( cosThetaMax < 0.999999f ) )
  {
    // Uniform solid-angle cone sampling over the visible sphere cap for physically accurate soft penumbras
    float  cosTheta = 1.0f - iAreaUv.x * (1.0f - cosThetaMax);
    float  sinTheta = sqrt(max(0.0f, 1.0f - cosTheta * cosTheta));
    float  phi      = 2.0f * kPi * iAreaUv.y;
    float3 up       = ( abs(centerDir.y) < 0.999f ) ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 tangent  = normalize(cross(up, centerDir));
    float3 bitan    = cross(centerDir, tangent);
    oLightDir       = normalize(tangent * (cos(phi) * sinTheta) + bitan * (sin(phi) * sinTheta) + centerDir * cosTheta);

    float  disc     = max(0.0f, radiusSq - distSq * (sinTheta * sinTheta));
    float  tHit     = dist * cosTheta - sqrt(disc);
    oMaxShadowT     = max(tHit - 4e-3f, 1e-4f);
  }
  else
  {
    oLightDir   = centerDir;
    oMaxShadowT = max(dist - radius - 4e-3f, 1e-4f);
  }
}

public bool IntersectSphereLight(
  float3    iCenter,
  float     iRadius,
  float3    iRayOrig,
  float3    iRayDir,
  out float oHitDist )
{
  float3 oc    = iRayOrig - iCenter;
  float  halfB = dot(oc, iRayDir);
  float  c     = dot(oc, oc) - iRadius * iRadius;
  float  disc  = halfB * halfB - c;
  if ( disc < 0.0f )
  {
    oHitDist = 0.0f;
    return false;
  }

  float sqrtDisc = sqrt(disc);
  float t = -halfB - sqrtDisc;
  if ( t <= 1e-4f )
    t = -halfB + sqrtDisc;
  if ( t <= 1e-4f )
  {
    oHitDist = 0.0f;
    return false;
  }

  oHitDist = t;
  return true;
}

public bool IntersectRectLight(
  float3    iOrig,
  float3    iDirU,
  float3    iDirV,
  float3    iRayOrig,
  float3    iRayDir,
  out float oHitDist )
{
  float3 cr    = cross(iDirU, iDirV);
  float  crLen = length(cr);
  if ( crLen <= 1e-6f )
  {
    oHitDist = 0.0f;
    return false;
  }

  float3 n     = cr / crLen;
  float  denom = dot(n, iRayDir);
  if ( abs(denom) <= 1e-6f )
  {
    oHitDist = 0.0f;
    return false;
  }

  float t = dot(iOrig - iRayOrig, n) / denom;
  if ( t <= 1e-4f )
  {
    oHitDist = 0.0f;
    return false;
  }

  float3 p      = (iRayOrig + t * iRayDir) - iOrig;
  float  u      = dot(p, iDirU);
  float  uLenSq = dot(iDirU, iDirU);
  if ( ( u >= 0.0f ) && ( u <= uLenSq ) )
  {
    float v      = dot(p, iDirV);
    float vLenSq = dot(iDirV, iDirV);
    if ( ( v >= 0.0f ) && ( v <= vLenSq ) )
    {
      oHitDist = t;
      return true;
    }
  }

  oHitDist = 0.0f;
  return false;
}

public bool TraceVisibleLight(
  GpuLightData * iLights,
  uint           iLightCount,
  float3         iRayOrig,
  float3         iRayDir,
  float          iMaxDist,
  out float3     oLightColor,
  out float      oHitDist )
{
  float closestDist = iMaxDist;
  bool  hitLight    = false;
  oLightColor       = float3(0.0f);
  oHitDist          = iMaxDist;

  for ( uint i = 0u; i < iLightCount; ++i )
  {
    GpuLightData light = iLights[i];
    float t   = 0.0f;
    bool  hit = false;
    if ( light._Type == 1u ) // SphereLight
      hit = IntersectSphereLight(light._Position, max(light._Radius, 0.02f), iRayOrig, iRayDir, t);
    else if ( light._Type == 0u ) // RectLight
      hit = IntersectRectLight(light._Position, light._DirU, light._DirV, iRayOrig, iRayDir, t);

    if ( hit && ( t > 1e-4f ) && ( t < closestDist ) )
    {
      closestDist = t;
      oLightColor = light._Emission * max(light._Intensity, 0.01f);
      oHitDist    = t;
      hitLight    = true;
    }
  }

  return hitLight;
}
