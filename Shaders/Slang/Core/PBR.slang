// Core PBR & G-Buffer math helpers (shared by Deferred and PathTracer Slang shaders)

module PBR;

public static const float kPi = 3.14159265359f;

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
