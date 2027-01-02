// Vulkan 1.3 Forward Transparency & Dielectric Glass Reflection Pass
// Dual-compiled for HwRayQueryTracer (USE_HW_RAY_QUERY=1) and ComputeBvhTracer (USE_HW_RAY_QUERY=0).
// Composites back-to-front sorted transparent & transmissive instances over DeferredHDR using PremultipliedAlpha.

import Bindless;
import ClipSpace;
import GpuScene;
import PBR;
import RayTracing;
import SkyAtmosphereCommon;
#if USE_HW_RAY_QUERY
import HwRayQueryTracer;
#else
import ComputeBvhTracer;
#endif

struct DeferredCameraGpu
{
  float4x4 _ViewProj;
  float4x4 _InvViewProj;
  float4x4 _PrevViewProj;
  float3   _CameraPos;
  float    _Near;
  float3   _BackgroundColor;
  float    _Far;
  float    _Exposure;
  uint     _ToneMapping;
  uint     _Width;
  uint     _Height;
  uint     _EnvMapTexIdx;
  uint     _EnvMapSamplerIdx;
  float    _SkyRotationRad;
  uint     _Pad0;
  float4x4 _UnjitteredViewProj;
  uint64_t _SkyParamsAddr;
  uint64_t _SkyPad;
};

struct TransparentParamsGpu
{
  uint64_t _VerticesAddr;
  uint64_t _IndicesAddr;
  uint64_t _InstancesAddr;
  uint64_t _MaterialsAddr;
  uint64_t _LightsAddr;
  uint64_t _CameraAddr;
  uint64_t _BvhAddr;
  uint     _LightCount;
  uint     _DefaultSamplerIdx;

  property GpuVertex *         _Vertices  { get { return (GpuVertex *)_VerticesAddr; } }
  property uint *              _Indices   { get { return (uint *)_IndicesAddr; } }
  property GpuInstanceData *   _Instances { get { return (GpuInstanceData *)_InstancesAddr; } }
  property GpuMaterialData *   _Materials { get { return (GpuMaterialData *)_MaterialsAddr; } }
  property GpuLightData *      _Lights    { get { return (GpuLightData *)_LightsAddr; } }
  property DeferredCameraGpu * _Camera    { get { return (DeferredCameraGpu *)_CameraAddr; } }
};

struct TransparentPushParams
{
  TransparentParamsGpu * _Params;
  uint                   _InstanceIndex;
  uint                   _HasAccel;
};

[[vk::push_constant]]
TransparentPushParams gPush;

struct VSOut
{
  float4 _ClipPos     : SV_Position;
  float3 _WorldPos    : TEXCOORD0;
  float3 _WorldNormal : TEXCOORD1;
  float2 _Uv          : TEXCOORD2;
  nointerpolation uint _MaterialIndex : TEXCOORD3;
};

[shader("vertex")]
VSOut VSMain( uint iVertexId : SV_VertexID )
{
  TransparentParamsGpu p = gPush._Params[0];
  GpuInstanceData inst = p._Instances[gPush._InstanceIndex];
  GpuVertex v = p._Vertices[inst._VertexOffset + iVertexId];

  float4 worldPos = mul(inst._WorldMatrix, float4(v._Position, 1.0f));
  DeferredCameraGpu cam = p._Camera[0];

  float3 worldNrm = mul((float3x3)inst._WorldMatrix, v._Normal);
  float  nLen     = length(worldNrm);
  worldNrm = ( nLen > 1e-6f ) ? ( worldNrm / nLen ) : float3(0.0f, 1.0f, 0.0f);

  VSOut o;
  o._ClipPos       = ClipPosToApi(mul(cam._ViewProj, worldPos));
  o._WorldPos      = worldPos.xyz;
  o._WorldNormal   = worldNrm;
  o._Uv            = float2(v._U, v._V);
  o._MaterialIndex = inst._MaterialIndex;
  return o;
}

float3 SampleSkyEnvironment( DeferredCameraGpu iCam, float3 iDir, float iRoughness )
{
  if ( iCam._EnvMapTexIdx != 0xFFFFFFFFu )
  {
    SamplerState envSamp = GetBindlessSampler(iCam._EnvMapSamplerIdx);
    Texture2D    envTex  = GetBindlessTexture(iCam._EnvMapTexIdx);
    uint envW, envH, envMips;
    envTex.GetDimensions(0, envW, envH, envMips);
    float maxMip = max(float(envMips) - 1.0f, 0.0f);
    float2 eqUv  = DirectionToEquirectUv(iDir, iCam._SkyRotationRad);
    float  lod   = clamp(iRoughness * max(maxMip - 2.0f, 0.0f), 0.0f, maxMip);
    return min(envTex.SampleLevel(envSamp, eqUv, lod).rgb, float3(20.0f));
  }
  return iCam._BackgroundColor;
}

float3 TraceGlassReflection<T : IRayTracer>(
  T                    iTracer,
  TransparentParamsGpu iP,
  DeferredCameraGpu    iCam,
  Ray                  iRay,
  float                iRoughness )
{
  // Hit opaque geometry (0x01u) so glass reflects room interiors, terrain, and buildings, and skybox on miss
  RayHit hit = iTracer.TraceClosest(iRay, 0x01u);
  if ( !hit._Hit )
    return SampleSkyEnvironment(iCam, iRay._Direction, iRoughness);

  HitSurface surf     = EvaluateHitSurface(hit, iP._Vertices, iP._Indices, iP._Instances);
  GpuMaterialData mat = iP._Materials[surf._MaterialIndex];
  float3 albedo       = mat._Albedo;
  if ( mat._BaseColorTexIdx != 0xFFFFFFFFu )
  {
    SamplerState texSamp = GetBindlessSampler(iP._DefaultSamplerIdx);
    albedo *= SrgbToLinear(GetBindlessTexture(mat._BaseColorTexIdx).SampleLevel(texSamp, surf._Uv, 1.5f).rgb);
  }

  float3 N = surf._WorldNormal;
  if ( mat._NormalTexIdx != 0xFFFFFFFFu )
  {
    SamplerState texSamp = GetBindlessSampler(iP._DefaultSamplerIdx);
    float3 mapN = GetBindlessTexture(mat._NormalTexIdx).SampleLevel(texSamp, surf._Uv, 1.5f).xyz;
    N = PerturbNormalTBN(N, surf._WorldTangent, surf._WorldBitangent, mapN);
  }
  if ( dot(N, iRay._Direction) > 0.0f )
    N = -N;

  float3 ambient = float3(0.0f);
  if ( iCam._EnvMapTexIdx != 0xFFFFFFFFu )
  {
    float3 envIrr = SampleSkyEnvironment(iCam, N, 1.0f);
    ambient = albedo * (1.0f - mat._Metallic) * min(envIrr, float3(4.0f)) * 0.55f;
  }

  float3 col = mat._Emission + ambient;
  float3 V   = -iRay._Direction;
  for ( uint li = 0u; li < iP._LightCount; ++li )
  {
    GpuLightData light = iP._Lights[li];
    float3 L;
    float3 rad;
    float  maxShadowT;
    EvaluateLightSample(light, surf._WorldPos, float2(0.5f, 0.5f), L, rad, maxShadowT);
    if ( dot(N, L) > 0.0f )
      col += EvaluateDirectPBR(albedo, mat._Metallic, mat._Roughness, N, V, L, rad);
  }
  return col;
}

[shader("fragment")]
float4 FSMain( VSOut iIn ) : SV_Target0
{
  TransparentParamsGpu p = gPush._Params[0];
  DeferredCameraGpu cam  = p._Camera[0];
  GpuMaterialData mat    = p._Materials[iIn._MaterialIndex];
  SamplerState defSamp   = GetBindlessSampler(p._DefaultSamplerIdx);

  float3 albedo    = mat._Albedo;
  float  baseAlpha = saturate(mat._Opacity);
  float  metallic  = saturate(mat._Metallic);
  float  roughness = clamp(mat._Roughness, 0.03f, 1.0f);
  float3 emission  = mat._Emission;
  float  specTrans = saturate(mat._SpecTrans);

  if ( mat._BaseColorTexIdx != 0xFFFFFFFFu )
  {
    float4 texColor = GetBindlessTexture(mat._BaseColorTexIdx).Sample(defSamp, iIn._Uv);
    albedo *= SrgbToLinear(texColor.rgb);
    if ( mat._AlphaMode != 0u )
      baseAlpha *= saturate(texColor.a);
  }

  if ( ( baseAlpha <= 1e-3f ) && ( specTrans <= 1e-3f ) )
    discard;
  // Opaque texels of non-transmissive AlphaMode::Blend materials are already shaded & depth-written in Deferred_GBuffer
  if ( ( mat._AlphaMode == 1u ) && ( specTrans <= 0.01f ) && ( mat._Opacity >= 0.99f ) && ( baseAlpha >= 0.99f ) )
    discard;

  float materialAo = 1.0f;
  if ( mat._MetalRoughTexIdx != 0xFFFFFFFFu )
  {
    float4 mr = GetBindlessTexture(mat._MetalRoughTexIdx).Sample(defSamp, iIn._Uv);
    roughness = clamp(roughness * mr.g, 0.03f, 1.0f);
    metallic  = saturate(metallic * mr.b);
    if ( ( mat._Flags & 1u ) != 0u )
    {
      float aoStrength = float(( mat._Flags >> 8u ) & 0xFFu) / 255.0f;
      materialAo = lerp(1.0f, saturate(mr.r), aoStrength);
    }
  }

  if ( mat._EmissionTexIdx != 0xFFFFFFFFu )
  {
    emission *= SrgbToLinear(GetBindlessTexture(mat._EmissionTexIdx).Sample(defSamp, iIn._Uv).rgb);
  }

  float3 toCam    = cam._CameraPos - iIn._WorldPos;
  float  viewDist = length(toCam);
  float3 V        = ( viewDist > 1e-5f ) ? ( toCam / viewDist ) : float3(0.0f, 0.0f, 1.0f);
  float3 N        = normalize(iIn._WorldNormal);
  if ( dot(N, V) < 0.0f )
    N = -N;
  if ( mat._NormalTexIdx != 0xFFFFFFFFu )
  {
    float3 mapN = GetBindlessTexture(mat._NormalTexIdx).Sample(defSamp, iIn._Uv).xyz;
    N = PerturbNormalScreenSpace(N, iIn._WorldPos, iIn._Uv, mapN);
  }

  float ior    = max(mat._IOR, 1.0f);
  float dielF0 = pow((ior - 1.0f) / (ior + 1.0f), 2.0f);
  float3 F0    = lerp(float3(max(dielF0, 0.04f)), albedo, metallic);
  float  NdotV = max(dot(N, V), 1e-4f);
  float3 F     = FresnelSchlick(NdotV, F0);
  float  fMax  = saturate(max(F.x, max(F.y, F.z)));

  float3 directDiffuse  = float3(0.0f);
  float3 directSpecular = float3(0.0f);

  for ( uint li = 0u; li < p._LightCount; ++li )
  {
    GpuLightData light = p._Lights[li];
    float3 L;
    float3 lightRad;
    float  maxShadowT;
    EvaluateLightSample(light, iIn._WorldPos, float2(0.5f, 0.5f), L, lightRad, maxShadowT);

    float NdotL = max(dot(N, L), 0.0f);
    if ( NdotL <= 0.0f )
      continue;

    float3 H    = normalize(V + L);
    float NdotH = max(dot(N, H), 0.0f);
    float HdotV = max(dot(H, V), 0.0f);

    float  D  = DistributionGGX(NdotH, roughness);
    float  G  = GeometrySmith(NdotV, NdotL, roughness);
    float3 Fl = FresnelSchlick(HdotV, F0);

    directSpecular += ((D * G * Fl) / max(4.0f * NdotV * NdotL, 1e-5f)) * lightRad * NdotL;
    directDiffuse  += ((float3(1.0f) - Fl) * (1.0f - metallic) * albedo / kPi) * lightRad * NdotL;
  }

  float3 R = normalize(reflect(-V, N));
  float3 reflCol;
  if ( ( gPush._HasAccel != 0u ) && ( roughness < 0.78f ) )
  {
    float normalBias = max(3e-3f, viewDist * 2.5e-3f);
    Ray reflRay;
    reflRay._Origin    = iIn._WorldPos + N * normalBias;
    reflRay._TMin      = max(1e-3f, viewDist * 5e-4f);
    reflRay._Direction = R;
    reflRay._TMax      = 500.0f;

#if USE_HW_RAY_QUERY
    HwRayQueryTracer tracer = HwRayQueryTracer(GetSceneTlas());
#else
    GpuComputeBvhAddresses * bvhPtr = (GpuComputeBvhAddresses *)p._BvhAddr;
    ComputeBvhTracer tracer = ComputeBvhTracer(bvhPtr[0], p._Vertices, p._Indices);
#endif
    reflCol = TraceGlassReflection(tracer, p, cam, reflRay, roughness);
  }
  else
  {
    reflCol = SampleSkyEnvironment(cam, R, roughness);
  }

  float  reflFade      = saturate(1.0f - roughness * 0.75f);
  float  specOcclusion = ComputeSpecularOcclusion(NdotV, materialAo, roughness);
  float3 envSpecular   = reflCol * F * reflFade * specOcclusion;

  float3 ambient = float3(0.0f);
  if ( cam._EnvMapTexIdx != 0xFFFFFFFFu )
  {
    float3 envIrr = SampleSkyEnvironment(cam, N, 1.0f);
    ambient = albedo * (1.0f - metallic) * min(envIrr, float3(4.0f)) * 0.55f * materialAo;
  }

  // Body coverage vs Fresnel reflection coverage (premultiplied alpha composite)
  float bodyAlpha = baseAlpha * (1.0f - specTrans);
  float outAlpha;
  if ( specTrans > 0.01f )
    outAlpha = saturate(lerp(bodyAlpha, 1.0f, fMax) * baseAlpha);
  else
    outAlpha = saturate(lerp(bodyAlpha, 1.0f, fMax * bodyAlpha));

  float3 bodyLit   = emission + (ambient + directDiffuse) * (1.0f - specTrans);
  float3 glassTint = albedo * specTrans * (1.0f - fMax) * 0.10f * (ambient + directDiffuse);
  float3 premulRgb = bodyLit * bodyAlpha + glassTint * baseAlpha + (directSpecular + envSpecular) * baseAlpha;

  if ( cam._SkyParamsAddr != 0u )
  {
    SkyAtmosphereGpuParams skyP = ((SkyAtmosphereGpuParams *)cam._SkyParamsAddr)[0];
    float2 screenUv = iIn._ClipPos.xy / max(float2(float(cam._Width), float(cam._Height)), float2(1.0f));
    float3 toWorld  = iIn._WorldPos - cam._CameraPos;
    float  viewDist = length(toWorld);
    float4 ap       = EvaluateAerialPerspective(skyP, screenUv, viewDist);
    premulRgb       = premulRgb * ap.a + ap.rgb * outAlpha;
    float4 fog      = EvaluateHeightFog(skyP, cam._CameraPos, iIn._WorldPos, toWorld, viewDist);
    premulRgb       = premulRgb * (1.0f - fog.a) + fog.rgb * (fog.a * outAlpha);
  }

  return float4(max(premulRgb, float3(0.0f)), outAlpha);
}
