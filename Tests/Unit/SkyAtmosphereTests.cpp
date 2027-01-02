#include "Unit/SkyAtmosphereTests.h"

#include "FpsGameMap.h"
#include "Mesh.h"
#include "ProceduralMesh.h"
#include "RenderSettings.h"
#include "Scene.h"
#include "SkyAtmosphereSettings.h"
#include "SoftwareRasterizer.h"

#include <RTRT/Gpu/Device.h>
#include <RTRT/Gpu/RenderGraph.h>
#include <RTRT/Gpu/SlangCompiler.h>
#include <RTRT/Render/DeferredPipeline.h>
#include <RTRT/Render/GpuAccelStruct.h>
#include <RTRT/Render/GpuScene.h>
#include <RTRT/Render/PathTracerPipeline.h>
#include <RTRT/Render/SkyAtmosphere.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <vector>

namespace RTRT
{
namespace Tests
{

namespace
{

bool Near( float iA, float iB, float iEps = 1e-4f )
{
  return std::abs(iA - iB) <= iEps;
}

bool NearVec3( const Vec3 & iA, const Vec3 & iB, float iEps = 1e-4f )
{
  return Near(iA.x, iB.x, iEps) && Near(iA.y, iB.y, iEps) && Near(iA.z, iB.z, iEps);
}

float HalfToFloat( uint16_t iH )
{
  const uint32_t sign = ( iH & 0x8000u ) << 16u;
  uint32_t exp  = ( iH >> 10u ) & 0x1Fu;
  uint32_t mant = iH & 0x03FFu;
  uint32_t fBits = 0u;
  if ( exp == 0u )
  {
    if ( mant != 0u )
    {
      exp = 113u;
      while ( ( mant & 0x0400u ) == 0u )
      {
        mant <<= 1u;
        --exp;
      }
      mant &= 0x03FFu;
      fBits = sign | ( exp << 23u ) | ( mant << 13u );
    }
    else
    {
      fBits = sign;
    }
  }
  else if ( exp == 31u )
  {
    fBits = sign | 0x7F800000u | ( mant << 13u );
  }
  else
  {
    fBits = sign | ( ( exp + 112u ) << 23u ) | ( mant << 13u );
  }
  float out = 0.0f;
  std::memcpy(&out, &fBits, sizeof(out));
  return out;
}

void BuildSimpleSkyTestScene( Scene & oScene )
{
  oScene.Clear();

  Material groundMat;
  groundMat._Albedo    = Vec3(0.45f, 0.45f, 0.45f);
  groundMat._Roughness = 0.85f;
  groundMat._Metallic  = 0.0f;
  const int groundMatId = oScene.AddMaterial(groundMat, "GroundMat");

  Material sphereMat;
  sphereMat._Albedo    = Vec3(0.75f, 0.72f, 0.68f);
  sphereMat._Roughness = 0.35f;
  sphereMat._Metallic  = 0.1f;
  const int sphereMatId = oScene.AddMaterial(sphereMat, "SphereMat");

  Mesh * groundMesh = ProceduralMesh::CreateCube("SkyTestGround");
  const int groundMeshId = oScene.AddMesh(groundMesh);

  const Mat4x4 groundXform = glm::scale(glm::translate(Mat4x4(1.0f), Vec3(0.0f, -1.1f, 0.0f)), Vec3(20.0f, 0.2f, 20.0f));
  MeshInstance groundInst("Ground", groundMeshId, groundMatId, groundXform);
  oScene.AddMeshInstance(groundInst);

  Mesh * sphereMesh = ProceduralMesh::CreateUVSphere("SkyTestSphere", 12, 20);
  const int sphereMeshId = oScene.AddMesh(sphereMesh);

  const Mat4x4 sphereXform = glm::scale(glm::translate(Mat4x4(1.0f), Vec3(0.0f, -0.2f, -3.5f)), Vec3(0.8f));
  MeshInstance sphereInst("Sphere", sphereMeshId, sphereMatId, sphereXform);
  oScene.AddMeshInstance(sphereInst);

  oScene.GetCamera() = Camera(Vec3(0.0f, 1.0f, 4.0f), Vec3(0.0f, 1.2f, -2.0f), 60.0f);
  oScene.GetCamera().SetZNearFar(0.1f, 200.0f);
}

} // namespace

// ----------------------------------------------------------------------------
// 1. Sun Direction & Time-of-Day Astronomy
// ----------------------------------------------------------------------------

bool TestSkySunDirectionTimeOfDay()
{
  SkyAtmosphereSettings s;
  s._Mode               = SkyMode::Atmosphere;
  s._UseDirectSunAngles = false;
  s._LatitudeDeg        = 35.0f;
  s._SunAzimuthDeg      = 0.0f;

  s._TimeOfDayHours = 6.0f;
  const Vec3 dSunrise = ComputeSunDirection(s);
  if ( !Near(glm::length(dSunrise), 1.0f, 1e-4f) || !Near(dSunrise.y, 0.0f, 1e-4f) )
  {
    std::cerr << "TestSkySunDirectionTimeOfDay: sunrise dir invalid y=" << dSunrise.y << "\n";
    return false;
  }

  s._TimeOfDayHours = 12.0f;
  const Vec3 dNoon = ComputeSunDirection(s);
  const float expectedNoonY = std::cos(35.0f * 3.14159265f / 180.0f);
  if ( !Near(dNoon.y, expectedNoonY, 1e-3f) || ( dNoon.y <= 0.7f ) )
  {
    std::cerr << "TestSkySunDirectionTimeOfDay: noon dir invalid y=" << dNoon.y << "\n";
    return false;
  }

  s._TimeOfDayHours = 18.0f;
  const Vec3 dSunset = ComputeSunDirection(s);
  if ( !Near(dSunset.y, 0.0f, 1e-4f) || ( dSunset.x * dSunrise.x >= 0.0f ) )
  {
    std::cerr << "TestSkySunDirectionTimeOfDay: sunset dir invalid\n";
    return false;
  }

  s._TimeOfDayHours = 0.0f;
  const Vec3 dMidnight = ComputeSunDirection(s);
  if ( dMidnight.y >= -0.5f )
  {
    std::cerr << "TestSkySunDirectionTimeOfDay: midnight should be below horizon y=" << dMidnight.y << "\n";
    return false;
  }

  // Direct angle override
  s._UseDirectSunAngles    = true;
  s._DirectSunElevationDeg = 45.0f;
  s._DirectSunAzimuthDeg   = 90.0f;
  const Vec3 dDirect = ComputeSunDirection(s);
  const float invSqrt2 = 0.70710678f;
  if ( !NearVec3(dDirect, Vec3(invSqrt2, invSqrt2, 0.0f), 1e-3f) )
  {
    std::cerr << "TestSkySunDirectionTimeOfDay: direct sun angles mismatch\n";
    return false;
  }

  // Day cycle wrap-around
  s._UseDirectSunAngles = false;
  s._TimeOfDayHours     = 23.5f;
  s._DayCycleSpeed      = 2.0f;
  if ( !AdvanceTimeOfDay(s, 0.5f) || !Near(s._TimeOfDayHours, 0.5f, 1e-4f) )
  {
    std::cerr << "TestSkySunDirectionTimeOfDay: AdvanceTimeOfDay wrap failed hours=" << s._TimeOfDayHours << "\n";
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// 2. CPU Transmittance, Presets & Auto-Driven Sun Light
// ----------------------------------------------------------------------------

bool TestSkyCpuTransmittanceAndPresets()
{
  SkyAtmosphereSettings s;
  s._Mode = SkyMode::Atmosphere;

  const Vec3 tZenith  = EvaluateCpuSunTransmittance(s, Vec3(0.0f, 1.0f, 0.0f), 0.05f);
  const Vec3 tHorizon = EvaluateCpuSunTransmittance(s, glm::normalize(Vec3(1.0f, 0.05f, 0.0f)), 0.05f);
  const Vec3 tBelow   = EvaluateCpuSunTransmittance(s, glm::normalize(Vec3(1.0f, -0.3f, 0.0f)), 0.05f);

  for ( int c = 0; c < 3; ++c )
  {
    if ( !std::isfinite(tZenith[c]) || ( tZenith[c] <= 0.0f ) || ( tZenith[c] > 1.0f ) )
      return false;
    if ( !std::isfinite(tHorizon[c]) || ( tHorizon[c] < 0.0f ) || ( tHorizon[c] > 1.0f ) )
      return false;
    if ( tZenith[c] <= tHorizon[c] )
    {
      std::cerr << "TestSkyCpuTransmittanceAndPresets: zenith transmittance should exceed horizon\n";
      return false;
    }
  }

  // Rayleigh scattering attenuates blue much stronger than red near the horizon
  if ( tHorizon.r <= tHorizon.b )
  {
    std::cerr << "TestSkyCpuTransmittanceAndPresets: expected red > blue transmittance near horizon\n";
    return false;
  }

  if ( glm::length(tBelow) > 1e-5f )
  {
    std::cerr << "TestSkyCpuTransmittanceAndPresets: expected 0 transmittance below planet horizon\n";
    return false;
  }

  // Verify all presets yield finite analytical sky & valid sun light
  const SkyAtmospherePreset presets[] = {
    SkyAtmospherePreset::ClearEarth,
    SkyAtmospherePreset::GoldenHour,
    SkyAtmospherePreset::HazyDusty,
    SkyAtmospherePreset::Mars
  };
  for ( SkyAtmospherePreset p : presets )
  {
    ApplySkyAtmospherePreset(s, p);
    const Vec3 skyUp = EvaluateCpuAnalyticalSky(s, Vec3(0.0f, 1.0f, 0.0f), true);
    const Light sun  = BuildAtmosphereSunLight(s, 0.0f);
    if ( !std::isfinite(skyUp.x) || !std::isfinite(skyUp.y) || !std::isfinite(skyUp.z) )
      return false;
    if ( static_cast<int>(sun._Type + 0.5f) != static_cast<int>(LightType::DistantLight) )
      return false;
    if ( !std::isfinite(sun._Emission.x) || ( sun._Radius <= 0.0f ) )
      return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// 3. GPU LUT Validation (Transmittance, Sky-View, Dynamic SkyLight CDF)
// ----------------------------------------------------------------------------

bool TestSkyAtmosphereGpuLutValidation()
{
  std::string err;
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName  = "SkyAtmosphereLutTest";
  ci._Headless = true;
  if ( !device.Initialize(ci, &err) )
  {
    std::cerr << "TestSkyAtmosphereGpuLutValidation: Device init failed: " << err << "\n";
    return false;
  }

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize(&err) )
  {
    std::cerr << "TestSkyAtmosphereGpuLutValidation: Slang init failed: " << err << "\n";
    return false;
  }

  Render::SkyAtmosphere sky;
  if ( !sky.Initialize(device, &compiler, &err) )
  {
    std::cerr << "TestSkyAtmosphereGpuLutValidation: SkyAtmosphere init failed: " << err << "\n";
    return false;
  }

  SkyAtmosphereSettings s;
  s._Mode           = SkyMode::Atmosphere;
  s._TimeOfDayHours = 12.0f;

  const Mat4x4 view = glm::lookAt(Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 1.0f, -1.0f), Vec3(0.0f, 1.0f, 0.0f));
  const Mat4x4 proj = glm::perspective(glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 200.0f);
  const Mat4x4 invVP = glm::inverse(proj * view);

  // Readback buffers for Transmittance LUT (RGBA16F), SkyView LUT (RGBA16F), and SkyLight CDF (R32F)
  const size_t transBytes = static_cast<size_t>(Render::SkyAtmosphere::kTransmittanceW) * Render::SkyAtmosphere::kTransmittanceH * 8u;
  const size_t svBytes    = static_cast<size_t>(Render::SkyAtmosphere::kSkyViewW) * Render::SkyAtmosphere::kSkyViewH * 8u;
  const size_t cdfCount   = static_cast<size_t>(Render::SkyAtmosphere::kSkyLightW) * Render::SkyAtmosphere::kSkyLightH;
  const size_t cdfBytes   = cdfCount * sizeof(float);

  auto makeReadback = [&]( size_t iSize ) {
    Gpu::BufferDesc bd;
    bd._Size        = iSize;
    bd._Usage       = Gpu::BufferUsage::TransferDst;
    bd._MemoryUsage = Gpu::MemoryUsage::GpuToCpu;
    return device.CreateBuffer(bd);
  };

  Gpu::BufferHandle rbTrans = makeReadback(transBytes);
  Gpu::BufferHandle rbSv    = makeReadback(svBytes);
  Gpu::BufferHandle rbCdf   = makeReadback(cdfBytes);

  {
    Gpu::RenderGraph graph;
    if ( !sky.RecordUpdate(graph, s, invVP, Vec3(0.0f, 1.0f, 0.0f), true) )
    {
      std::cerr << "TestSkyAtmosphereGpuLutValidation: RecordUpdate failed\n";
      return false;
    }
    const Render::SkyAtmosphereGpuInfo info = sky.GetGpuInfo();
    graph.AddTransferPass("ReadbackSkyLuts",
      {
        Gpu::PassResourceAccess::ReadTexture(info._TransmittanceLutTex, Gpu::ResourceState::TransferSrc),
        Gpu::PassResourceAccess::ReadTexture(info._SkyViewLutTex,       Gpu::ResourceState::TransferSrc),
        Gpu::PassResourceAccess::ReadTexture(info._SkyLightCdfTex,      Gpu::ResourceState::TransferSrc)
      },
      [&]( Gpu::CommandList & ioCmd ) {
        ioCmd.CopyTextureToBuffer(info._TransmittanceLutTex, rbTrans, 0u);
        ioCmd.CopyTextureToBuffer(info._SkyViewLutTex,       rbSv,    0u);
        ioCmd.CopyTextureToBuffer(info._SkyLightCdfTex,      rbCdf,   0u);
      });
    graph.Compile();
    if ( !device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) { graph.Execute(device, ioCmd, false); }) )
    {
      std::cerr << "TestSkyAtmosphereGpuLutValidation: ExecuteImmediate failed\n";
      return false;
    }
  }

  std::vector<uint16_t> transHalf(transBytes / 2u);
  std::vector<uint16_t> svHalf(svBytes / 2u);
  std::vector<float>    cdfVals(cdfCount);
  device.ReadbackBuffer(rbTrans, transHalf.data(), transBytes);
  device.ReadbackBuffer(rbSv,    svHalf.data(),    svBytes);
  device.ReadbackBuffer(rbCdf,   cdfVals.data(),   cdfBytes);

  // Check Transmittance LUT: finite, [0..1], zenith (u=0, v=0) > horizon (u=1, v=0)
  for ( uint16_t h : transHalf )
  {
    const float v = HalfToFloat(h);
    if ( !std::isfinite(v) || ( v < -1e-3f ) || ( v > 1.01f ) )
    {
      std::cerr << "TestSkyAtmosphereGpuLutValidation: invalid transmittance value " << v << "\n";
      return false;
    }
  }
  const float transZenithB  = HalfToFloat(transHalf[2u]); // (x=0, y=0) -> u=0 (dMin = zenith)
  const float transHorizonB = HalfToFloat(transHalf[(Render::SkyAtmosphere::kTransmittanceW - 1u) * 4u + 2u]); // (x=W-1, y=0) -> u=1 (horizon)
  if ( transZenithB <= transHorizonB )
  {
    std::cerr << "TestSkyAtmosphereGpuLutValidation: expected zenith blue transmittance (" << transZenithB
              << ") > horizon (" << transHorizonB << ")\n";
    return false;
  }

  // Check Sky-View LUT: finite, non-negative, noon zenith (top row) is bluer than red
  for ( uint16_t h : svHalf )
  {
    const float v = HalfToFloat(h);
    if ( !std::isfinite(v) || ( v < -1e-3f ) )
    {
      std::cerr << "TestSkyAtmosphereGpuLutValidation: invalid SkyView value " << v << "\n";
      return false;
    }
  }
  const size_t zenithRowIdx = (static_cast<size_t>(Render::SkyAtmosphere::kSkyViewH - 2u) * Render::SkyAtmosphere::kSkyViewW + Render::SkyAtmosphere::kSkyViewW / 2u) * 4u;
  const float svZenithR = HalfToFloat(svHalf[zenithRowIdx + 0u]);
  const float svZenithB = HalfToFloat(svHalf[zenithRowIdx + 2u]);
  if ( ( svZenithB <= svZenithR ) || ( svZenithB <= 1e-3f ) )
  {
    std::cerr << "TestSkyAtmosphereGpuLutValidation: expected blue noon zenith, got R=" << svZenithR << " B=" << svZenithB << "\n";
    return false;
  }

  // Check SkyLight CDF: finite, monotonically non-decreasing, positive total weight
  float prev = 0.0f;
  for ( size_t i = 0; i < cdfCount; ++i )
  {
    if ( !std::isfinite(cdfVals[i]) || ( cdfVals[i] < prev - 1e-4f ) )
    {
      std::cerr << "TestSkyAtmosphereGpuLutValidation: CDF non-monotonic at " << i << "\n";
      return false;
    }
    prev = cdfVals[i];
  }
  if ( cdfVals.back() <= 0.0f )
  {
    std::cerr << "TestSkyAtmosphereGpuLutValidation: CDF total weight <= 0\n";
    return false;
  }

  device.DestroyBuffer(rbTrans);
  device.DestroyBuffer(rbSv);
  device.DestroyBuffer(rbCdf);
  sky.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// 4. Deferred vs PathTracer Sky Parity (Noon & Sunset)
// ----------------------------------------------------------------------------

bool TestSkyAtmosphereDeferredVsPathTracerParity()
{
  std::string err;
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName  = "SkyParityTest";
  ci._Headless = true;
  if ( !device.Initialize(ci, &err) )
    return false;

  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize(&err) )
    return false;

  Render::GpuScene gpuScene;
  Render::GpuAccelStruct accel;
  Render::SkyAtmosphere sky;
  Render::DeferredPipeline deferred;
  Render::PathTracerPipeline pt;

  if ( !gpuScene.Initialize(device, &compiler, &err)
    || !accel.Initialize(device, &err)
    || !sky.Initialize(device, &compiler, &err)
    || !deferred.Initialize(device, &compiler, &err, Gpu::Format::RGBA32Float)
    || !pt.Initialize(device, &compiler, &err, Gpu::Format::RGBA8Unorm) )
  {
    std::cerr << "TestSkyAtmosphereDeferredVsPathTracerParity: init failed: " << err << "\n";
    return false;
  }

  Scene scene;
  BuildSimpleSkyTestScene(scene);

  bool needFull = false;
  bool needTlas = false;
  gpuScene.SyncFromLegacyScene(scene, 0x1FFul, needFull, needTlas);
  if ( !accel.Build(gpuScene, &err) )
    return false;

  const uint32_t W = 128u;
  const uint32_t H = 96u;
  const float aspect = static_cast<float>(W) / static_cast<float>(H);
  Camera & cam = scene.GetCamera();
  Mat4x4 viewM(1.0f);
  cam.ComputeLookAtMatrix(viewM);
  Mat4x4 projM = glm::perspectiveRH_ZO(glm::radians(cam.GetFOV()), aspect, 0.1f, 200.0f);
  projM[1][1] *= -1.0f; // Vulkan NDC Y-down
  const Mat4x4 vp    = projM * viewM;
  const Mat4x4 invVP = glm::inverse(vp);

  Render::DeferredCameraData defCam;
  defCam._ViewProj    = vp;
  defCam._InvViewProj = invVP;
  defCam._PrevViewProj = vp;
  defCam._ViewMatrix  = viewM;
  defCam._ProjMatrix  = projM;
  defCam._CameraPos   = cam.GetPos();
  defCam._CameraRight = cam.GetRight();
  defCam._CameraUp    = cam.GetUp();
  defCam._CameraForward = cam.GetForward();
  defCam._Near        = 0.1f;
  defCam._Far         = 200.0f;
  defCam._FovYRadians = glm::radians(cam.GetFOV());
  defCam._Exposure    = 1.0f;
  defCam._ToneMapping = false;

  Render::PathTracerCameraData ptCam;
  ptCam._CameraPos     = cam.GetPos();
  ptCam._CameraForward = cam.GetForward();
  ptCam._CameraRight   = cam.GetRight();
  ptCam._CameraUp      = cam.GetUp();
  ptCam._FovYDegrees   = cam.GetFOV();
  ptCam._Exposure      = 1.0f;
  ptCam._ToneMapping   = false;

  Render::PathTracerSettings ptSettings;
  ptSettings._MaxBounces      = 2u;
  ptSettings._SamplesPerFrame = 2u;

  auto renderPair = [&]( float iTimeOfDay, std::vector<float> & oDef, std::vector<float> & oPt ) -> bool
  {
    SkyAtmosphereSettings s;
    s._Mode             = SkyMode::Atmosphere;
    s._TimeOfDayHours   = iTimeOfDay;
    s._SunAzimuthDeg    = 160.0f;
    s._CloudsEnabled    = false;
    s._SunShaftsEnabled = false;

    const Light sun = BuildAtmosphereSunLight(s, cam.GetPos().y);
    gpuScene.SetInjectedSunLight(&sun);

    {
      Gpu::RenderGraph skyGraph;
      if ( !sky.RecordUpdate(skyGraph, s, invVP, cam.GetPos(), true) )
        return false;
      skyGraph.Compile();
      if ( !device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) { skyGraph.Execute(device, ioCmd, false); }) )
        return false;
    }

    if ( !deferred.RenderToLinearCpuImage(gpuScene, defCam, W, H, oDef, &accel, nullptr, nullptr, &sky) )
      return false;

    if ( !pt.RenderToCpuImage(gpuScene, accel, ptCam, ptSettings, W, H, 2u, oPt, nullptr, nullptr, &sky) )
      return false;

    return true;
  };

  std::vector<float> defNoon, ptNoon, defSunset, ptSunset;
  if ( !renderPair(12.0f, defNoon, ptNoon) || !renderPair(17.75f, defSunset, ptSunset) )
  {
    std::cerr << "TestSkyAtmosphereDeferredVsPathTracerParity: render failed\n";
    return false;
  }

  // Compare top sky band (rows 2..15) between Deferred and PathTracer at Noon:
  // both evaluate EvaluateSkyRadiance(Sky-View LUT + Sun Disk) so sky pixels should match closely.
  double skyDiffSum = 0.0;
  double noonSkyR = 0.0, noonSkyB = 0.0, sunsetSkyR = 0.0, sunsetSkyB = 0.0;
  double noonLum = 0.0, sunsetLum = 0.0;
  int skyCount = 0;

  for ( uint32_t y = 2u; y < 16u; ++y )
  {
    for ( uint32_t x = 0u; x < W; ++x )
    {
      const size_t idx = (static_cast<size_t>(y) * W + x) * 4u;
      for ( int c = 0; c < 3; ++c )
      {
        if ( !std::isfinite(defNoon[idx + c]) || !std::isfinite(ptNoon[idx + c])
          || !std::isfinite(defSunset[idx + c]) || !std::isfinite(ptSunset[idx + c]) )
          return false;
        skyDiffSum += std::abs(defNoon[idx + c] - ptNoon[idx + c]);
      }
      noonSkyR   += defNoon[idx + 0u];
      noonSkyB   += defNoon[idx + 2u];
      sunsetSkyR += defSunset[idx + 0u];
      sunsetSkyB += defSunset[idx + 2u];
      noonLum    += 0.2126 * defNoon[idx + 0u] + 0.7152 * defNoon[idx + 1u] + 0.0722 * defNoon[idx + 2u];
      sunsetLum  += 0.2126 * defSunset[idx + 0u] + 0.7152 * defSunset[idx + 1u] + 0.0722 * defSunset[idx + 2u];
      ++skyCount;
    }
  }

  const double meanSkyDiff = skyDiffSum / static_cast<double>(skyCount * 3);
  if ( meanSkyDiff > 0.05 )
  {
    std::cerr << "TestSkyAtmosphereDeferredVsPathTracerParity: sky parity diff too high: " << meanSkyDiff << "\n";
    return false;
  }

  if ( noonLum <= sunsetLum )
  {
    std::cerr << "TestSkyAtmosphereDeferredVsPathTracerParity: expected noon sky brighter than sunset ("
              << noonLum << " vs " << sunsetLum << ")\n";
    return false;
  }

  const double noonRB   = noonSkyR / std::max(noonSkyB, 1e-6);
  const double sunsetRB = sunsetSkyR / std::max(sunsetSkyB, 1e-6);
  if ( sunsetRB <= noonRB )
  {
    std::cerr << "TestSkyAtmosphereDeferredVsPathTracerParity: expected warmer sunset R/B ("
              << sunsetRB << ") > noon R/B (" << noonRB << ")\n";
    return false;
  }

  // Verify clean deactivation back to EnvMap mode
  gpuScene.SetInjectedSunLight(nullptr);
  sky.SetInactive();
  std::vector<float> defOff;
  if ( !deferred.RenderToLinearCpuImage(gpuScene, defCam, W, H, defOff, &accel, nullptr, nullptr, &sky) )
    return false;

  pt.Shutdown();
  deferred.Shutdown();
  sky.Shutdown();
  accel.Shutdown();
  gpuScene.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// 5. SoftwareRasterizer Analytical Sky Validation
// ----------------------------------------------------------------------------

bool TestSkyAtmosphereSoftwareRasterizer()
{
  Scene scene;
  BuildSimpleSkyTestScene(scene);

  RenderSettings settings;
  settings._RenderResolution = Vec2i(96, 64);
  settings._WindowResolution = Vec2i(96, 64);
  settings._EnableBackGround = true;
  settings._EnableSkybox     = true;
  settings._ToneMapping      = true;
  settings._Exposure         = 1.2f;
  settings._Gamma            = 2.0f;
  settings._ShadingType      = ShadingType::PBR;
  settings._NbThreads        = 1u;
  settings._SkyAtmosphere._Mode           = SkyMode::Atmosphere;
  settings._SkyAtmosphere._TimeOfDayHours = 12.0f;

  SoftwareRasterizer raster(scene, settings);
  if ( 0 != raster.Initialize() )
    return false;

  raster.Notify(DirtyState::SceneMeshData);
  raster.Notify(DirtyState::SceneInstances);
  raster.Notify(DirtyState::SceneMaterials);
  raster.Notify(DirtyState::SceneCamera);
  raster.Notify(DirtyState::RenderSettings);
  if ( ( 0 != raster.Update() ) || ( 0 != raster.RenderToTexture() ) )
  {
    raster.Done();
    return false;
  }

  auto avgTopRowRB = [&]( double & oR, double & oB ) {
    const auto & buf = raster.GetColorBuffer();
    oR = 0.0;
    oB = 0.0;
    // SoftwareRasterizer row y = H-1 is top of screen
    const int topY = settings._RenderResolution.y - 2;
    for ( int x = 0; x < settings._RenderResolution.x; ++x )
    {
      const RGBA8 px = buf[static_cast<size_t>(x + topY * settings._RenderResolution.x)];
      oR += static_cast<double>(px._R) / 255.0;
      oB += static_cast<double>(px._B) / 255.0;
    }
    oR /= static_cast<double>(settings._RenderResolution.x);
    oB /= static_cast<double>(settings._RenderResolution.x);
  };

  double noonR = 0.0, noonB = 0.0;
  avgTopRowRB(noonR, noonB);
  if ( ( noonB <= noonR ) || ( noonB < 0.1 ) )
  {
    std::cerr << "TestSkyAtmosphereSoftwareRasterizer: expected blue noon sky, got R=" << noonR << " B=" << noonB << "\n";
    raster.Done();
    return false;
  }

  settings._SkyAtmosphere._TimeOfDayHours = 17.85f;
  raster.Notify(DirtyState::RenderSettings);
  if ( ( 0 != raster.Update() ) || ( 0 != raster.RenderToTexture() ) )
  {
    raster.Done();
    return false;
  }

  double sunsetR = 0.0, sunsetB = 0.0;
  avgTopRowRB(sunsetR, sunsetB);
  if ( ( sunsetR / std::max(sunsetB, 1e-4) ) <= ( noonR / std::max(noonB, 1e-4) ) )
  {
    std::cerr << "TestSkyAtmosphereSoftwareRasterizer: expected sunset warmer than noon\n";
    raster.Done();
    return false;
  }

  // Moonlit Night preset: sky must stay dark (no inverted star boxes / double gamma)
  // and directly sampling the moon direction must return a bright visible disk.
  ApplySkyAtmospherePreset(settings._SkyAtmosphere, SkyAtmospherePreset::MoonlitNight);
  settings._SkyAtmosphere._Mode = SkyMode::Atmosphere;
  raster.Notify(DirtyState::RenderSettings);
  if ( ( 0 != raster.Update() ) || ( 0 != raster.RenderToTexture() ) )
  {
    raster.Done();
    return false;
  }

  double nightR = 0.0, nightB = 0.0;
  avgTopRowRB(nightR, nightB);
  if ( ( nightB >= 0.08 ) || ( nightB >= noonB * 0.2 ) )
  {
    std::cerr << "TestSkyAtmosphereSoftwareRasterizer: expected dark Moonlit Night sky, got R=" << nightR << " B=" << nightB << " (noonB=" << noonB << ")\n";
    raster.Done();
    return false;
  }

  const Vec3 moonDir = ComputeMoonDirection(settings._SkyAtmosphere);
  const Vec3 moonCol = EvaluateCpuAnalyticalSky(settings._SkyAtmosphere, moonDir, true);
  if ( ( moonDir.y <= 0.1f ) || ( glm::length(moonCol) <= 0.3f ) )
  {
    std::cerr << "TestSkyAtmosphereSoftwareRasterizer: expected bright visible moon disk at Moonlit Night\n";
    raster.Done();
    return false;
  }

  raster.Done();
  return true;
}

// ----------------------------------------------------------------------------
// 6. FpsGameMap Sky Atmosphere Serialization Round-Trip
// ----------------------------------------------------------------------------

bool TestFpsGameMapSkySerialization()
{
  const std::filesystem::path tmpDir = std::filesystem::temp_directory_path();
  const std::filesystem::path mapPath = tmpDir / "rtrt_sky_atmosphere_test.fpsmap";

  FPS::FpsGameMap src;
  src._Name             = "Sky Test Map";
  src._HasSkyAtmosphere = true;
  ApplySkyAtmospherePreset(src._SkyAtmosphere, SkyAtmospherePreset::Mars);
  src._SkyAtmosphere._Mode                 = SkyMode::Atmosphere;
  src._SkyAtmosphere._TimeOfDayHours       = 16.25f;
  src._SkyAtmosphere._SunAzimuthDeg        = 210.5f;
  src._SkyAtmosphere._LatitudeDeg          = 22.0f;
  src._SkyAtmosphere._DayCycleSpeed        = 0.35f;
  src._SkyAtmosphere._UseDirectSunAngles   = true;
  src._SkyAtmosphere._DirectSunElevationDeg = 28.5f;
  src._SkyAtmosphere._DirectSunAzimuthDeg  = 115.0f;
  src._SkyAtmosphere._AerialPerspectiveMaxKm = 48.0f;

  if ( !FPS::FpsGameMapLoader::Save(mapPath.string(), src) )
  {
    std::cerr << "TestFpsGameMapSkySerialization: Save failed\n";
    return false;
  }

  FPS::FpsGameMap dst;
  const bool loaded = FPS::FpsGameMapLoader::Load(mapPath.string(), dst);
  std::error_code ec;
  std::filesystem::remove(mapPath, ec);

  if ( !loaded || !dst._HasSkyAtmosphere )
  {
    std::cerr << "TestFpsGameMapSkySerialization: Load failed or missing sky_atmosphere\n";
    return false;
  }

  const SkyAtmosphereSettings & a = src._SkyAtmosphere;
  const SkyAtmosphereSettings & b = dst._SkyAtmosphere;
  if ( ( a._Mode != b._Mode )
    || ( a._DriveSunLight != b._DriveSunLight )
    || ( a._UseDirectSunAngles != b._UseDirectSunAngles )
    || !Near(a._TimeOfDayHours, b._TimeOfDayHours, 1e-3f)
    || !Near(a._SunAzimuthDeg, b._SunAzimuthDeg, 1e-3f)
    || !Near(a._LatitudeDeg, b._LatitudeDeg, 1e-3f)
    || !Near(a._DayCycleSpeed, b._DayCycleSpeed, 1e-3f)
    || !Near(a._DirectSunElevationDeg, b._DirectSunElevationDeg, 1e-3f)
    || !Near(a._DirectSunAzimuthDeg, b._DirectSunAzimuthDeg, 1e-3f)
    || !Near(a._PlanetRadiusKm, b._PlanetRadiusKm, 1e-2f)
    || !Near(a._AtmosphereHeightKm, b._AtmosphereHeightKm, 1e-2f)
    || !NearVec3(a._RayleighScattering, b._RayleighScattering, 1e-4f)
    || !NearVec3(a._MieScattering, b._MieScattering, 1e-4f)
    || !NearVec3(a._GroundAlbedo, b._GroundAlbedo, 1e-4f)
    || !Near(a._AerialPerspectiveMaxKm, b._AerialPerspectiveMaxKm, 1e-2f) )
  {
    std::cerr << "TestFpsGameMapSkySerialization: field mismatch after round-trip\n";
    return false;
  }

  return true;
}

} // namespace Tests
} // namespace RTRT
