#version 410 core

in vec2 fragUV;
layout(location = 0) out vec4 fragColor;
layout(location = 1) out vec4 fragNormal;
layout(location = 2) out vec4 fragPosition;
layout(location = 3) out vec4 fragAlbedo;

#include Constants.glsl
#include Globals.glsl
#include Structures.glsl
#include RNG.glsl
#include Textures.glsl
#include Material.glsl
#include Scene.glsl
#include Intersections.glsl
#include Sampling.glsl
#include RayTrace.glsl
#include BRDF.glsl
#include ToneMapping.glsl
#include DisneyBSDF.glsl

// ============================================================================
// Uniforms
// ============================================================================

uniform vec2           u_Resolution;
uniform vec2           u_TileOffset;
uniform vec2           u_InvNbTiles;
uniform float          u_Time;
uniform int            u_FrameNum;
uniform int            u_NbCompleteFrames;
uniform vec3           u_BackgroundColor;
uniform Camera         u_Camera;
uniform int            u_TiledRendering    = 0;
uniform int            u_RussianRoulette   = 1;
uniform int            u_NbSamplesPerPixel = 1;
uniform int            u_NbBounces         = 1;
uniform int            u_EnableBackground  = 0;
uniform int            u_EnableEnvMap      = 0;
uniform float          u_EnvMapRotation    = 0.f;
uniform float          u_EnvMapTotalWeight = 1.f;
uniform float          u_EnvMapIntensity   = 1.f;
uniform vec2           u_EnvMapRes;
uniform sampler2D      u_EnvMap;
uniform sampler2D      u_EnvMapCDF;

// Ocean water simulation uniforms
uniform int            u_HasOceanWater       = 0;
uniform int            u_OceanWaterMatID     = -1;
uniform sampler2D      u_OceanNormalFoam0;
uniform sampler2D      u_OceanNormalFoam1;
uniform float          u_OceanPatchSize0     = 64.0;
uniform float          u_OceanPatchSize1     = 17.28;
uniform float          u_OceanTime           = 0.0;
uniform vec3           u_OceanShallowColor   = vec3(0.14, 0.48, 0.52);
uniform vec3           u_OceanDeepColor      = vec3(0.02, 0.10, 0.18);
uniform vec3           u_OceanAbsorption     = vec3(0.45, 0.12, 0.08);
uniform float          u_OceanRoughness      = 0.06;
uniform float          u_OceanIOR            = 1.333;
uniform float          u_OceanFoamThreshold  = 0.25;
uniform float          u_OceanFoamShoreDepth = 1.20;
uniform float          u_OceanDepthFade      = 1.50;

float OceanHash21( vec2 p )
{
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}

float OceanValueNoise( vec2 p )
{
  vec2 i = floor(p);
  vec2 f = fract(p);
  vec2 u = f * f * ( 3.0 - 2.0 * f );
  float a = OceanHash21(i + vec2(0.0, 0.0));
  float b = OceanHash21(i + vec2(1.0, 0.0));
  float c = OceanHash21(i + vec2(0.0, 1.0));
  float d = OceanHash21(i + vec2(1.0, 1.0));
  return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float OceanFoamNoise( vec2 iWorldXZ, float iTime )
{
  vec2 p1 = iWorldXZ * 0.45 + vec2(iTime * 0.18, -iTime * 0.12);
  vec2 p2 = iWorldXZ * 1.15 - vec2(iTime * 0.25,  iTime * 0.21);
  return 0.65 * OceanValueNoise(p1) + 0.35 * OceanValueNoise(p2);
}

// ----------------------------------------------------------------------------
// DebugColor
// ----------------------------------------------------------------------------
vec3 DebugColor( in Ray iRay, in HitPoint iClosestHit )
{
  vec3 outColor;

  Material mat;
  LoadMaterial( iClosestHit, mat );

  if ( 2 == u_DebugMode )
  {
    outColor = mat._Albedo;
  }
  else if ( 3 == u_DebugMode )
  {
    outColor = vec3(mat._Metallic);
  }
  else if ( 4 == u_DebugMode )
  {
    outColor = vec3(mat._Roughness);
  }
  else if ( 5 == u_DebugMode )
  {
    outColor = abs(iClosestHit._Normal);
  }
  else if ( 6 == u_DebugMode )
  {
    outColor = vec3(iClosestHit._UV.x, iClosestHit._UV.y, 0.f);
  }
  else if ( 7 == u_DebugMode )
  {
    outColor = abs(iClosestHit._Normal);
  }

  return outColor;
}

// ----------------------------------------------------------------------------
// GetRay
// ----------------------------------------------------------------------------
Ray GetRay( in vec2 iCoordUV )
{
  Ray ray;

  float r1 = 2.0 * rand();
  float r2 = 2.0 * rand();

  vec2 jitter;
  jitter.x = ( r1 < 1.0 ) ? ( sqrt(r1) - 1.0 ) : ( 1.0 - sqrt(2.0 - r1) ) ;
  jitter.y = ( r2 < 1.0 ) ? ( sqrt(r2) - 1.0 ) : ( 1.0 - sqrt(2.0 - r2) ) ;
  jitter /= (u_Resolution * 0.5);

  vec2 centeredUV = ( 2. * iCoordUV - 1. ) + jitter;

  if ( 1 == u_Camera._Projection )
  {
    float halfHeight = u_Camera._OrthographicHeight * .5;
    ray._Orig = u_Camera._Pos
      + u_Camera._Right * centeredUV.x * halfHeight * ( u_Resolution.x / u_Resolution.y )
      + u_Camera._Up * centeredUV.y * halfHeight;
    ray._Dir = u_Camera._Forward;
  }
  else
  {
    float scale = tan(u_Camera._FOV * .5);
    centeredUV.x *= scale;
    centeredUV.y *= ( u_Resolution.y / u_Resolution.x ) * scale;
    if ( u_Camera._LensRadius > EPSILON )
    {
      vec2 randDisk = u_Camera._LensRadius * RandomInUnitDisk();
      vec3 randOffset = u_Camera._Right * randDisk.x + u_Camera._Up * randDisk.y;
      vec3 focalPoint = u_Camera._Pos + u_Camera._FocalDist * ( u_Camera._Right * centeredUV.x + u_Camera._Up * centeredUV.y + u_Camera._Forward );
      ray._Orig = u_Camera._Pos + randOffset;
      ray._Dir = normalize(focalPoint - ray._Orig);
    }
    else
    {
      ray._Orig = u_Camera._Pos;
      ray._Dir = normalize(u_Camera._Right * centeredUV.x + u_Camera._Up * centeredUV.y + u_Camera._Forward);
    }
  }

  return ray;
}

// ----------------------------------------------------------------------------
// DirectLight
// ----------------------------------------------------------------------------
vec3 DirectLight( in Ray iRay, in HitPoint iClosestHit, in Material iMat, float iEta )
{
  vec3 Ld = vec3(0.);
  vec3 scatterPos = iClosestHit._Pos + iClosestHit._Normal * RESOLUTION;

  // Environment Mapping
  if ( u_EnableEnvMap > 0 )
  {
    vec3 lightDir;
    vec4 envMapColPdf = SampleEnvMap(u_EnvMap, u_EnvMapRotation , u_EnvMapRes, u_EnvMapCDF, u_EnvMapTotalWeight, lightDir);
    float lightPdf = envMapColPdf.w;

    float cosTheta = dot(iClosestHit._Normal, lightDir);
    if ( ( cosTheta > 0. ) && ( lightPdf > EPSILON ) )
    {
      Ray shadowRay = Ray(scatterPos, lightDir);
      if ( !AnyHit( shadowRay, INFINITY ) )
      {
        //float pdf = cosTheta / PI;
        //vec3 f = BRDF(iClosestHit._Normal, -iRay._Dir, lightDir, iMat) * cosTheta;
        float pdf = 0.f;
        vec3 f =  DisneyEval( iClosestHit, iMat, iEta, -iRay._Dir, lightDir, pdf );
    
        float misWeight = PowerHeuristic(lightPdf, pdf);
        if ( misWeight > 0. )
          Ld += misWeight * envMapColPdf.rgb * f * u_EnvMapIntensity / lightPdf;
      }
    }
  }

  // Lights sampling
  if ( u_NbLights > 0 )
  {
    // Choose a light source randomly
    int lightInd = int(rand() * u_NbLights);

    LightDirectionSample lightSample;
    if ( !SampleLightDirection(scatterPos, u_Lights[lightInd], lightSample) )
      return Ld;

    vec3 lightDir = lightSample._Direction;
    float distToLight = lightSample._Distance;

    float cosTheta = dot(iClosestHit._Normal, lightDir);
    if ( cosTheta > 0. )
    {
      Ray shadowRay = Ray(scatterPos, lightDir);

      // Get the pdf value for this direction
      float lightPdf = lightSample._Pdf;
      for ( int j = 0; j < u_NbLights; ++j )
      {
        if ( j != lightInd )
          lightPdf += LightPDF(u_Lights[j], shadowRay);
      }
      lightPdf /= u_NbLights;

      if ( lightPdf > EPSILON )
      {
        if ( !AnyHit(shadowRay, distToLight) )
        {
          float pdf = 0.f;
          vec3 f = DisneyEval( iClosestHit, iMat, iEta, -iRay._Dir, lightDir, pdf );
    
          float misWeight = PowerHeuristic(lightPdf, pdf);
          if ( misWeight > 0. )
            Ld += misWeight * u_Lights[lightInd]._Emission * f / lightPdf;
        }
      }
    }
  }

  return Ld;
}

// ----------------------------------------------------------------------------
// Scatter
// ----------------------------------------------------------------------------
bool Scatter( in Ray iRay, in HitPoint iClosestHit, in Material iMat, in float iEta, out ScatterRecord oScatterRecord )
{
  oScatterRecord = ScatterRecord(SCATTER_NONE, vec3(0.f), 0.f, vec3(0.f));

  oScatterRecord._Attenuation = DisneySample( iClosestHit, iMat, iEta, -iRay._Dir, oScatterRecord._Dir, oScatterRecord._P );

  if ( oScatterRecord._P < EPSILON )
    return false;

  oScatterRecord._Type = SCATTER_RANDOM;
  return true;
}

// ----------------------------------------------------------------------------
// PathSample
// ----------------------------------------------------------------------------
vec3 PathSample( in Ray iStartRay, in vec2 iCoordUV )
{
  // Ray cast
  vec3 radiance = vec3(0.f);
  vec3 throughput = vec3(1.f);

  const int MaxPathSegments = 128;

  ScatterRecord scatterSample = ScatterRecord(SCATTER_RANDOM, vec3(0.f), 0.f, vec3(0.f));

  float eta = 1.5f;
  Ray ray = iStartRay;
  for ( int depth = 0; ; ++depth )
  {
    HitPoint closestHit;
    TraceRay(ray, closestHit);

    if ( 0 == depth )
    {
      if ( closestHit._Dist < -RESOLUTION )
      {
        fragPosition = vec4(INFINITY, INFINITY, INFINITY, 1.f);
        fragNormal = vec4(-ray._Dir, 1.f);
        fragAlbedo = vec4(1.f);
      }
      else
      {
        fragPosition = vec4(closestHit._Pos, 1.f);
        fragNormal = vec4(closestHit._Normal, 1.f);
      }
    }

    // NO HIT
    if ( closestHit._Dist < -RESOLUTION )
    {
      if ( ( depth > 0 ) || ( 1 == u_EnableBackground ) )
      {
        if ( u_EnableEnvMap > 0 )
        {
          vec3 bgDir = ray._Dir;
          if ( ( 0 == depth ) && ( 1 == u_Camera._Projection ) )
          {
            vec2 centeredUV = ( 2. * iCoordUV - 1. );
            float scale = tan(u_Camera._FOV * .5);
            centeredUV.x *= scale;
            centeredUV.y *= ( u_Resolution.y / u_Resolution.x ) * scale;
            bgDir = normalize(u_Camera._Right * centeredUV.x + u_Camera._Up * centeredUV.y + u_Camera._Forward);
          }
          vec4 envMapColPdf = SampleEnvMap(bgDir, u_EnvMap, u_EnvMapRotation , u_EnvMapRes, u_EnvMapTotalWeight);

          float misWeight = 1.;
          // Gather radiance from envmap and use scatterSample.pdf from previous bounce for MIS
          if ( depth > 0 )
            misWeight = PowerHeuristic(scatterSample._P, envMapColPdf.w);

          if( misWeight > 0. )
          {
            vec3 envRadiance = misWeight * envMapColPdf.rgb * throughput * u_EnvMapIntensity;
            if ( depth > 0 )
            {
              float envLum = Luminance(envRadiance);
              const float MaxIndirectRadiance = 35.f;
              if ( envLum > MaxIndirectRadiance )
                envRadiance *= ( MaxIndirectRadiance / envLum );
            }
            radiance += envRadiance;
          }
        }
        else
          radiance += u_BackgroundColor * throughput;
      }

      break;
    }

    // DEBUG
    if ( u_DebugMode > 1 )
    {
      radiance += DebugColor( ray, closestHit );
      if ( 0 == depth )
        fragAlbedo = vec4(1.f);
      break;
    }

    // EMITTER
    if ( closestHit._IsEmitter )
    {
      if ( 0 == depth )
        fragAlbedo = vec4(1.f);

      float misWeight = 1.;
      if ( ( depth > 0 ) && ( closestHit._LightID >= 0 ) )
      {
        float lightP = LightPDF(u_Lights[closestHit._LightID], ray);
        misWeight = PowerHeuristic(scatterSample._P, lightP);
      }

      if ( misWeight > 0. )
      {
        vec3 emitRadiance = misWeight * u_Lights[closestHit._LightID]._Emission * throughput;
        if ( depth > 0 )
        {
          float emitLum = Luminance(emitRadiance);
          const float MaxIndirectRadiance = 35.f;
          if ( emitLum > MaxIndirectRadiance )
            emitRadiance *= ( MaxIndirectRadiance / emitLum );
        }
        radiance += emitRadiance;
      }
      break;
    }

    // MATERIAL PROPERTIES
    Material mat;
    LoadMaterial(closestHit, mat);

    if ( ( u_HasOceanWater != 0 ) && ( closestHit._MaterialID == u_OceanWaterMatID ) )
    {
      vec2 uv0 = closestHit._Pos.xz / max(u_OceanPatchSize0, 1.0);
      vec2 uv1 = closestHit._Pos.xz / max(u_OceanPatchSize1, 1.0);
      vec4 nf0 = textureLod(u_OceanNormalFoam0, uv0, 0.0);
      vec4 nf1 = textureLod(u_OceanNormalFoam1, uv1, 0.0);

      float waterDepth = 12.0;
      vec3 seabedAlbedo = u_OceanDeepColor;
      if ( 0 == depth )
      {
        Ray depthRay;
        depthRay._Orig = closestHit._Pos - vec3(0.0, 0.005, 0.0);
        depthRay._Dir  = vec3(0.0, -1.0, 0.0);
        HitPoint bedHit;
        TraceRay(depthRay, bedHit);
        if ( bedHit._Dist >= 0.0 )
        {
          waterDepth = bedHit._Dist + 0.005;
          Material bedMat;
          LoadMaterial(bedHit, bedMat);
          seabedAlbedo = bedMat._Albedo;
        }
      }

      float detailFade = 1.0 - smoothstep(35.0, 260.0, closestHit._Dist);
      float shoreWaveFade = smoothstep(0.0, max(u_OceanDepthFade, 0.05), waterDepth);

      vec3 n0 = ( length(nf0.xyz) > 0.001 ) ? normalize(nf0.xyz) : vec3(0.0, 1.0, 0.0);
      vec3 n1 = ( length(nf1.xyz) > 0.001 ) ? normalize(nf1.xyz) : vec3(0.0, 1.0, 0.0);
      // Slightly amplify XZ wave slope in PathTracer to compensate for flat quad (no vertex displacement)
      const float ptNormalScale = 1.45;
      vec3 combinedN = normalize(vec3(
        ( n0.x + n1.x * 0.65 * detailFade ) * ptNormalScale,
        max(0.05, n0.y * n1.y),
        ( n0.z + n1.z * 0.65 * detailFade ) * ptNormalScale
      ));
      vec3 geoN = closestHit._Normal;
      vec3 waveN = normalize(mix(vec3(0.0, 1.0, 0.0), combinedN, mix(0.25, 1.0, shoreWaveFade)));
      if ( !closestHit._FrontFace )
        waveN = -waveN;

      // Prevent grazing back-facing wave slopes from terminating DisneySample (localV.z <= 0)
      vec3 viewDir = -ray._Dir;
      float vDotWave = dot(waveN, viewDir);
      if ( vDotWave < 0.08 )
      {
        float fixT = clamp(( 0.08 - vDotWave ) / max(dot(geoN, viewDir) - vDotWave, 0.001), 0.0, 1.0);
        waveN = normalize(mix(waveN, geoN, fixT));
      }

      closestHit._Normal = waveN;
      vec3 refAxis = ( abs(waveN.y) < 0.99 ) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
      closestHit._Tangent = normalize(cross(refAxis, waveN));
      closestHit._Bitangent = cross(waveN, closestHit._Tangent);
      if ( 0 == depth )
        fragNormal = vec4(waveN, 1.0);

      float jacobian = ( length(nf0.xyz) > 0.001 ) ? min(nf0.a, 0.65 * nf0.a + 0.35 * nf1.a) : 1.0;
      float fNoise = OceanFoamNoise(closestHit._Pos.xz, u_OceanTime);
      float crestFoam = ( 1.0 - smoothstep(u_OceanFoamThreshold - 0.38, u_OceanFoamThreshold, jacobian) ) * smoothstep(0.25, 0.75, fNoise) * shoreWaveFade;
      float shoreBand = 1.0 - smoothstep(0.0, max(u_OceanFoamShoreDepth, 0.05), waterDepth);
      float shoreRipple = 0.5 + 0.5 * sin(waterDepth * 5.5 - u_OceanTime * 2.4 + fNoise * 3.0);
      float shoreFoam = shoreBand * smoothstep(0.22, 0.72, fNoise * 0.75 + shoreRipple * 0.35);
      float foam = clamp(max(crestFoam, shoreFoam), 0.0, 1.0);

      vec3 transmittance = exp(-max(u_OceanAbsorption, vec3(0.001)) * waterDepth);
      vec3 waterBodyColor = mix(u_OceanDeepColor, u_OceanShallowColor, exp(-waterDepth * 0.22));
      vec3 waterBase = mix(waterBodyColor, seabedAlbedo * mix(vec3(1.0), u_OceanShallowColor + vec3(0.5), 0.25), transmittance);

      mat._Albedo             = mix(waterBase, vec3(0.92, 0.95, 0.98), foam);
      mat._Roughness          = mix(clamp(u_OceanRoughness, 0.02, 0.5), 0.80, foam);
      mat._Ax                 = max(0.001, mat._Roughness * mat._Roughness);
      mat._Ay                 = mat._Ax;
      mat._Metallic           = 0.0;
      mat._IOR                = max(u_OceanIOR, 1.01);
      mat._Reflectance        = mix(0.55, 0.25, foam);
      mat._Clearcoat          = mix(0.85, 0.0, foam);
      mat._ClearcoatRoughness = max(0.002, u_OceanRoughness * u_OceanRoughness);
      mat._SpecTrans          = 0.0;
    }

    eta = ( closestHit._FrontFace || ( mat._SpecTrans <= 0.f ) ) ? ( 1.f / mat._IOR ) : ( mat._IOR );

    if ( 0 == depth )
    {
      float nonDiffuse = clamp(max(mat._SpecTrans, ( 1.f - mat._Roughness ) * ( 1.f - 0.5f * mat._Metallic )), 0.f, 1.f);
      vec3 guideAlbedo = mix(mat._Albedo, vec3(1.f), nonDiffuse * 0.5f);
      if ( length(mat._Emission) > EPSILON )
        guideAlbedo = vec3(1.f);
      fragAlbedo = vec4(max(guideAlbedo, vec3(0.04f)), 1.f);
    }

    radiance += mat._Emission * throughput; // Emission from meshes is not importance sampled

    if ( depth >= MaxPathSegments )
      break; // Maximum depth reached

    // DIRECT LIGHT
    if ( SCATTER_RANDOM == scatterSample._Type )
    {
      vec3 directRadiance = DirectLight(ray, closestHit, mat, eta) * throughput;
      if ( depth > 0 )
      {
        float dirLum = Luminance(directRadiance);
        const float MaxIndirectRadiance = 35.f;
        if ( dirLum > MaxIndirectRadiance )
          directRadiance *= ( MaxIndirectRadiance / dirLum );
      }
      radiance += directRadiance;
    }

    // SCATTER
    Scatter(ray, closestHit, mat, eta, scatterSample);
    if ( SCATTER_NONE == scatterSample._Type )
      break;

    throughput *= scatterSample._Attenuation / ( scatterSample._P + EPSILON );

    // NEXT RAY
    vec3 offsetNormal = ( dot(scatterSample._Dir, closestHit._Normal) >= 0.f ) ? closestHit._Normal : -closestHit._Normal;
    ray._Orig = closestHit._Pos + offsetNormal * RESOLUTION;
    ray._Dir = scatterSample._Dir;

    if ( depth >= u_NbBounces )
    {
      // Russian Roulette
      if ( u_RussianRoulette > 0 )
      {
        float maxThroughput = max( throughput.x, max( throughput.y, throughput.z ) );
        float q = min( maxThroughput + EPSILON, 0.95 ); // Lower throughput will lead to higher probability to cancel the path
        if ( rand() > q )
          break;
        float rrWeight = 1.0f / q;
        throughput *= rrWeight;
      }
      else
        break;
    }
  }

  return radiance;
}

// ----------------------------------------------------------------------------
// main
// ----------------------------------------------------------------------------
void main()
{
  vec2 coordUV = fragUV;
  if( 1 == u_TiledRendering )
    coordUV = mix(u_TileOffset, u_TileOffset + u_InvNbTiles, fragUV);

  vec3 radiance = vec3(0.f);
  for ( int i = 0; i < u_NbSamplesPerPixel; ++i )
  {
    // One Sobol index per sample: frame * spp + i
    InitRNG(gl_FragCoord.xy, max(u_FrameNum, 0) * u_NbSamplesPerPixel + i);

    Ray ray = GetRay(coordUV);
    radiance += PathSample(ray, coordUV);
  }
  radiance /= u_NbSamplesPerPixel;

  if ( 0 != u_ToneMapping )
  {
    radiance = ReinhardToneMapping_Luminance( radiance );
    radiance = GammaCorrection( radiance );
  }
  else
    radiance = max(radiance, 0.f);

  if ( any(isnan(radiance)) || any(isinf(radiance)) )
    radiance = vec3(0.f);

  fragColor = vec4(radiance, 1.f);
}
