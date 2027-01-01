#include "Phase0E4Tests.h"

#include <RTRT/Assets/AnimMetadata.h>
#include <RTRT/Assets/Loader.h>
#include <RTRT/Assets/Registry.h>
#include <RTRT/Assets/Vfs.h>
#include <RTRT/Framework/Audio/AudioEngine.h>
#include <RTRT/Gpu/Device.h>
#include <RTRT/Gpu/ShaderPack.h>
#include <RTRT/Gpu/SlangCompiler.h>
#include <RTRT/Render/DebugDrawPass.h>
#include <RTRT/Render/DeferredPipeline.h>
#include <RTRT/Render/ParticleSystem.h>
#include <RTRT/World/EntityWorld.h>
#include <RTRT/World/Serializer.h>

#include "RenderSettings.h"
#include "stb_image_write.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace RTRT::Tests
{

namespace
{

bool Check( bool iCond, const char * iMsg )
{
  if ( !iCond )
  {
    std::cerr << "[Phase0E4Tests FAIL] " << iMsg << std::endl;
    return false;
  }
  return true;
}

void WriteLe16( std::vector<uint8_t> & ioBuf, uint16_t iVal )
{
  ioBuf.push_back(static_cast<uint8_t>( iVal       & 0xFFu));
  ioBuf.push_back(static_cast<uint8_t>((iVal >> 8) & 0xFFu));
}

void WriteLe32( std::vector<uint8_t> & ioBuf, uint32_t iVal )
{
  ioBuf.push_back(static_cast<uint8_t>( iVal        & 0xFFu));
  ioBuf.push_back(static_cast<uint8_t>((iVal >> 8)  & 0xFFu));
  ioBuf.push_back(static_cast<uint8_t>((iVal >> 16) & 0xFFu));
  ioBuf.push_back(static_cast<uint8_t>((iVal >> 24) & 0xFFu));
}

bool WriteMinimalWav( const std::filesystem::path & iPath )
{
  constexpr uint32_t sampleRate = 44100u;
  constexpr uint16_t channels   = 1u;
  constexpr uint16_t bits       = 16u;
  constexpr uint32_t numSamples = 4410u; // 0.1 s
  constexpr uint32_t dataSize   = numSamples * channels * ( bits / 8u );

  std::vector<uint8_t> buf;
  buf.reserve(44u + dataSize);

  const char riff[4] = { 'R', 'I', 'F', 'F' };
  const char wave[4] = { 'W', 'A', 'V', 'E' };
  const char fmt[4]  = { 'f', 'm', 't', ' ' };
  const char data[4] = { 'd', 'a', 't', 'a' };

  buf.insert(buf.end(), riff, riff + 4);
  WriteLe32(buf, 36u + dataSize);
  buf.insert(buf.end(), wave, wave + 4);
  buf.insert(buf.end(), fmt, fmt + 4);
  WriteLe32(buf, 16u);
  WriteLe16(buf, 1u); // PCM
  WriteLe16(buf, channels);
  WriteLe32(buf, sampleRate);
  WriteLe32(buf, sampleRate * channels * ( bits / 8u ));
  WriteLe16(buf, static_cast<uint16_t>(channels * ( bits / 8u )));
  WriteLe16(buf, bits);
  buf.insert(buf.end(), data, data + 4);
  WriteLe32(buf, dataSize);

  for ( uint32_t i = 0u; i < numSamples; ++i )
  {
    const float t = static_cast<float>(i) / static_cast<float>(sampleRate);
    const float s = std::sin(2.0f * 3.14159265f * 440.0f * t) * 0.5f;
    const int16_t pcm = static_cast<int16_t>(s * 32767.0f);
    WriteLe16(buf, static_cast<uint16_t>(pcm));
  }

  std::ofstream out(iPath, std::ios::binary | std::ios::trunc);
  if ( !out.is_open() )
    return false;
  out.write(reinterpret_cast<const char *>(buf.data()), static_cast<std::streamsize>(buf.size()));
  return out.good();
}

} // namespace

// ----------------------------------------------------------------------------
// 1. Cross-Backend Metal MSL Validation
// ----------------------------------------------------------------------------
bool TestShaderCrossBackendMetalMslValidation()
{
  if ( !Check(Gpu::SlangCompiler::IsAvailable(), "SlangCompiler must be available for Metal MSL validation") )
    return false;

  Gpu::SlangCompiler compiler;
  std::string err;
  if ( !Check(compiler.Initialize(&err), ( "SlangCompiler::Initialize failed: " + err ).c_str()) )
    return false;

  const auto manifest = Gpu::ShaderPack::GetEngineShaderManifest(true);
  if ( !Check(manifest.size() >= 30u, "Engine shader manifest must list all core/deferred/pt/post/ocean/sky shaders") )
    return false;

  size_t failCount = 0u;
  for ( const auto & entry : manifest )
  {
    Gpu::SlangCompileRequest req;
    req._FilePath     = entry._FilePath;
    req._EntryPoint   = entry._EntryPoint;
    req._Stage        = entry._Stage;
    req._TargetFormat = Gpu::ShaderBinaryFormat::MetalSource;
    req._SearchPaths  = entry._SearchPaths;
    req._Macros       = entry._Macros;

    const Gpu::SlangCompileResult res = compiler.Compile(req);
    if ( !res._Success || res._Blob._MetalSource.empty() )
    {
      std::cerr << "[MetalMSL FAIL] " << entry._FilePath
                << " (" << entry._EntryPoint << "): " << res._Diagnostics << std::endl;
      ++failCount;
    }
  }

  if ( failCount > 0u )
  {
    std::cerr << "[Phase0E4Tests FAIL] " << failCount << " / " << manifest.size()
              << " shaders failed MetalSource (MSL) compilation." << std::endl;
    return false;
  }

  std::cout << "  [MetalMSL] Verified " << manifest.size() << " / " << manifest.size()
            << " shaders compile cleanly to MetalSource." << std::endl;
  return true;
}

// ----------------------------------------------------------------------------
// 2. VFS & .rtrtpak Archive Mount + Asset/Scene/Audio Loading
// ----------------------------------------------------------------------------
bool TestVfsPakArchiveMountAndAssetLoad()
{
  const std::filesystem::path tempRoot = std::filesystem::temp_directory_path() / "rtrt_e4_vfs_test";
  const std::filesystem::path pakPath  = std::filesystem::temp_directory_path() / "rtrt_e4_test_assets.rtrtpak";

  std::error_code ec;
  std::filesystem::remove_all(tempRoot, ec);
  std::filesystem::remove(pakPath, ec);
  std::filesystem::create_directories(tempRoot, ec);

  // 1. Write 4x4 RGBA PNG
  const uint8_t rgba[4 * 4 * 4] = {
    255,   0,   0, 255,    0, 255,   0, 255,    0,   0, 255, 255,  255, 255,   0, 255,
    255,   0, 255, 255,    0, 255, 255, 255,  255, 255, 255, 255,  128, 128, 128, 255,
     64,  64,  64, 255,  255, 128,   0, 255,    0, 128, 255, 255,  128,   0, 255, 255,
    128, 255,   0, 255,    0, 255, 128, 255,  255,   0, 128, 255,   32,  32,  32, 255
  };
  const std::filesystem::path pngPath = tempRoot / "textures" / "checker.png";
  std::filesystem::create_directories(pngPath.parent_path(), ec);
  if ( !Check(stbi_write_png(pngPath.string().c_str(), 4, 4, 4, rgba, 4 * 4) != 0, "Failed to write temp PNG") )
    return false;

  // 2. Write minimal WAV audio file
  const std::filesystem::path wavPath = tempRoot / "audio" / "beep.wav";
  std::filesystem::create_directories(wavPath.parent_path(), ec);
  if ( !Check(WriteMinimalWav(wavPath), "Failed to write temp WAV") )
    return false;

  // 3. Write .vfx.json particle preset
  Render::ParticlePresetDesc srcPreset;
  srcPreset._Name       = "PakBurst";
  srcPreset._BurstCount = 42u;
  srcPreset._EmitRate   = 12.5f;
  const std::filesystem::path vfxPath = tempRoot / "vfx" / "burst.vfx.json";
  std::filesystem::create_directories(vfxPath.parent_path(), ec);
  if ( !Check(Render::ParticlePresetDesc::SaveToFile(srcPreset, vfxPath.string()), "Failed to write temp .vfx.json") )
    return false;

  // 4. Write .animmeta.json sidecar
  Assets::Registry srcMetaAssets;
  Assets::Skeleton srcSkel;
  srcSkel._Name = "TestRig";
  srcSkel._JointNames = { "Root" };
  srcSkel._JointParents = { -1 };
  Assets::SkeletonSocket sock;
  sock._Name = "Muzzle";
  sock._JointName = "Root";
  sock._JointIndex = 0;
  sock._LocalPos = Vec3(0.0f, 0.25f, 1.0f);
  srcSkel._Sockets.push_back(sock);
  const Core::SkeletonHandle srcSkelH = srcMetaAssets.AddSkeleton(std::move(srcSkel), "TestRig");
  const std::filesystem::path animMetaPath = tempRoot / "anim" / "rig.animmeta.json";
  std::filesystem::create_directories(animMetaPath.parent_path(), ec);
  if ( !Check(Assets::AnimMetadata::SaveSidecarFile(animMetaPath.string(), srcMetaAssets, { srcSkelH }, {}), "Failed to write temp .animmeta.json") )
    return false;

  // 5. Write .world.json referencing textures/checker.png
  {
    Assets::Registry srcAssets;
    Assets::Texture tex;
    tex._Name       = "checker";
    tex._SourcePath = "textures/checker.png";
    const Core::TextureHandle texH = srcAssets.AddTexture(std::move(tex), "textures/checker.png");

    Assets::Material mat;
    mat._Name         = "PakMat";
    mat._BaseColorTex = texH;
    const Core::MaterialHandle matH = srcAssets.AddMaterial(std::move(mat), "PakMat");

    World::EntityWorld srcWorld;
    const Core::EntityHandle e = srcWorld.CreateEntity("PakEntity");
    World::RenderableComponent rend;
    rend._Material = matH;
    srcWorld.AddRenderable(e, rend);

    const std::filesystem::path worldPath = tempRoot / "worlds" / "scene.world.json";
    std::filesystem::create_directories(worldPath.parent_path(), ec);
    if ( !Check(World::Serializer::SaveWorld(worldPath.string(), srcWorld, srcAssets), "Failed to write temp .world.json") )
      return false;
  }

  // 6. Pack directory into .rtrtpak and DELETE all loose temp files
  std::string pakErr;
  if ( !Check(Assets::PakArchive::BuildFromDirectory(tempRoot.string(), pakPath.string(), &pakErr), ( "PakArchive::BuildFromDirectory failed: " + pakErr ).c_str()) )
    return false;

  std::filesystem::remove_all(tempRoot, ec);
  if ( !Check(!std::filesystem::exists(tempRoot, ec), "Loose temp directory should be deleted before VFS load test") )
    return false;

  // 7. Mount .rtrtpak and disable loose file access
  auto & vfs = Assets::Vfs::Get();
  vfs.UnmountAll();
  const bool prevAllowLoose = vfs.GetAllowLooseFiles();
  vfs.SetAllowLooseFiles(false);

  bool ok = true;
  ok = ok && Check(vfs.MountPak(pakPath.string(), &pakErr), ( "Vfs::MountPak failed: " + pakErr ).c_str());
  ok = ok && Check(vfs.Exists("worlds/scene.world.json"), "VFS must find worlds/scene.world.json");
  ok = ok && Check(vfs.Exists("textures\\checker.png"), "VFS must normalize backslashes for textures/checker.png");

  // Load full world + decoded texture from pak
  World::EntityWorld loadedWorld;
  Assets::Registry loadedAssets;
  RenderSettings dummySettings;
  ok = ok && Check(Assets::Loader::LoadScene("worlds/scene.world.json", loadedWorld, loadedAssets, dummySettings), "Assets::Loader::LoadScene from VFS failed");
  ok = ok && Check(loadedWorld.EntityCount() == 1u, "Loaded world must contain 1 entity");
  const Core::TextureHandle loadedTexH = loadedAssets.FindTexture("textures/checker.png");
  const Assets::Texture * loadedTex = loadedAssets.GetTexture(loadedTexH);
  ok = ok && Check(loadedTex != nullptr, "Loaded texture must exist in registry");
  ok = ok && Check(loadedTex && ( loadedTex->_Width == 4 ) && ( loadedTex->_Height == 4 ) && ( loadedTex->_PixelsU8.size() == 64u ),
                   "Loaded PNG texture from VFS must decode to 4x4 RGBA8 (64 bytes)");

  // Load .vfx.json from pak
  Render::ParticlePresetDesc loadedPreset;
  ok = ok && Check(Render::ParticlePresetDesc::LoadFromFile("vfx/burst.vfx.json", loadedPreset), "ParticlePresetDesc::LoadFromFile from VFS failed");
  ok = ok && Check(( loadedPreset._Name == "PakBurst" ) && ( loadedPreset._BurstCount == 42u ), "Loaded .vfx.json fields mismatch");

  // Load .animmeta.json from pak
  Assets::Registry dstMetaAssets;
  Assets::Skeleton dstSkel;
  dstSkel._Name = "TestRig";
  dstSkel._JointNames = { "Root" };
  dstSkel._JointParents = { -1 };
  const Core::SkeletonHandle dstSkelH = dstMetaAssets.AddSkeleton(std::move(dstSkel), "TestRig");
  ok = ok && Check(Assets::AnimMetadata::LoadSidecarFile("anim/rig.animmeta.json", dstMetaAssets), "AnimMetadata::LoadSidecarFile from VFS failed");
  const Assets::Skeleton * resolvedSkel = dstMetaAssets.GetSkeleton(dstSkelH);
  ok = ok && Check(resolvedSkel && ( resolvedSkel->_Sockets.size() == 1u ) && ( resolvedSkel->_Sockets[0]._Name == "Muzzle" ),
                   "Loaded .animmeta.json socket mismatch");

  // Load WAV audio from pak via ma_decode_memory
  AudioEngine audio;
  ok = ok && Check(audio.RegisterSoundFile("pak_beep", "audio/beep.wav"), "AudioEngine::RegisterSoundFile from VFS failed");
  ok = ok && Check(audio.HasSound("pak_beep"), "AudioEngine must contain pak_beep");

  // Cleanup
  vfs.UnmountAll();
  vfs.SetAllowLooseFiles(prevAllowLoose);
  std::filesystem::remove(pakPath, ec);
  return ok;
}

// ----------------------------------------------------------------------------
// 3. Offline ShaderPack Boot (No Live Slang)
// ----------------------------------------------------------------------------
bool TestShaderPackOfflineBootWithoutSlang()
{
  const std::filesystem::path packPath = std::filesystem::temp_directory_path() / "rtrt_e4_shaders.rtrtpack";
  std::error_code ec;
  std::filesystem::remove(packPath, ec);

  auto portablePack = std::make_shared<Gpu::ShaderPack>();
  // Build ShaderPack using live Slang compiler (emulating RTRTShaderPacker build step)
  {
    Gpu::SlangCompiler liveCompiler;
    std::string err;
    if ( !Check(liveCompiler.Initialize(&err), ( "Live SlangCompiler init failed: " + err ).c_str()) )
      return false;

    const auto manifest = Gpu::ShaderPack::GetEngineShaderManifest(true);
    Gpu::ShaderPack pack;
    for ( const auto & entry : manifest )
    {
      Gpu::SlangCompileRequest req;
      req._FilePath     = entry._FilePath;
      req._EntryPoint   = entry._EntryPoint;
      req._Stage        = entry._Stage;
      // Keep CompileFile's backend default so offline keys match runtime requests.
      req._SearchPaths  = entry._SearchPaths;
      req._Macros       = entry._Macros;

      const auto res = liveCompiler.Compile(req);
      if ( !Check(res._Success, ( "Failed to compile shader for ShaderPack: " + entry._FilePath + " (" + entry._EntryPoint + "): " + res._Diagnostics ).c_str()) )
        return false;

      const auto key = Gpu::ShaderPack::BuildCanonicalKey(req);
      pack.AddBlob(key, res.ToShaderBlob());
      bool native = false;
      for ( const auto & macro : req._Macros )
        if ( macro._Name == "USE_HW_RAY_QUERY" && macro._Value == "1" )
          native = true;
      if ( !native )
        portablePack->AddBlob(key, res.ToShaderBlob());
    }

    if ( !Check(pack.SaveToFile(packPath.string(), &err), ( "ShaderPack::SaveToFile failed: " + err ).c_str()) )
      return false;
  }

  // Boot headless DeferredPipeline + DebugDrawPass strictly from ShaderPack (NO live Slang)
  Gpu::SlangCompiler offlineCompiler;
  offlineCompiler.SetAllowLiveCompile(false);
  std::string err;
  if ( !Check(offlineCompiler.LoadShaderPack(packPath.string(), &err), ( "offlineCompiler.LoadShaderPack failed: " + err ).c_str()) )
  {
    std::filesystem::remove(packPath, ec);
    return false;
  }

  const auto t0 = std::chrono::steady_clock::now();
  bool ok = Check(offlineCompiler.Initialize(&err), ( "offlineCompiler.Initialize failed without live Slang: " + err ).c_str());

  Gpu::Device device;
  Gpu::DeviceCreateInfo devInfo;
  devInfo._Headless = true;
  devInfo._AppName  = "RTRT_E4_OfflineShaderPackTest";
  ok = ok && Check(device.Initialize(devInfo, &err), ( "Headless Device init failed: " + err ).c_str());

  Render::DeferredPipeline deferred;
  if ( ok )
  {
    ok = Check(deferred.Initialize(device, &offlineCompiler, &err, Gpu::Format::RGBA8Unorm),
               ( "DeferredPipeline offline boot failed: " + err ).c_str());
  }

  if ( ok && device.GetFeatures()._HasHardwareRayQuery )
    ok = Check(deferred.HasHardwareRayPipelines(), "Offline pack must supply all native deferred ray pipelines");

  Render::DebugDrawPass debugDraw;
  if ( ok )
  {
    ok = Check(debugDraw.Initialize(device, &offlineCompiler, Gpu::Format::RGBA8Unorm, &err),
               ( "DebugDrawPass offline boot failed: " + err ).c_str());
  }

  const auto t1 = std::chrono::steady_clock::now();
  const double bootMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

  if ( ok )
  {
    std::cout << "  [ShaderPack] Offline DeferredPipeline + DebugDrawPass boot (live Slang OFF): "
              << bootMs << " ms" << std::endl;
  }

  // Verify a miss strictly fails when live Slang is disabled
  {
    const auto missRes = offlineCompiler.CompileFile("Shaders/Slang/DoesNotExist.slang", "VSMain", Gpu::ShaderStage::Vertex);
    ok = ok && Check(!missRes._Success, "ShaderPack miss must fail when live Slang compilation is disabled");
  }

  debugDraw.Shutdown();
  deferred.Shutdown();
  if ( ok )
  {
    offlineCompiler.SetShaderPack(portablePack);
    ok = Check(deferred.Initialize(device, &offlineCompiler, &err, Gpu::Format::RGBA8Unorm)
               && !deferred.HasHardwareRayPipelines(), "Offline raster boot without optional ray queries");
    deferred.Shutdown();
  }
  device.Shutdown();
  std::filesystem::remove(packPath, ec);
  return ok;
}

// ----------------------------------------------------------------------------
// 4. Third-Party License Notice & Pure-OSS Build Hygiene Audit
// ----------------------------------------------------------------------------
bool TestThirdPartyLicenseNoticeAndPureOssBuildAudit()
{
  const std::vector<std::filesystem::path> candidates = {
    std::filesystem::path("Build/THIRD_PARTY_LICENSES.txt"),
    std::filesystem::path("../THIRD_PARTY_LICENSES.txt"),
    std::filesystem::path("THIRD_PARTY_LICENSES.txt")
  };

  std::filesystem::path foundPath;
  for ( const auto & p : candidates )
  {
    std::error_code ec;
    if ( std::filesystem::exists(p, ec) )
    {
      foundPath = p;
      break;
    }
  }

  if ( !Check(!foundPath.empty(), "THIRD_PARTY_LICENSES.txt must be generated by CMake") )
    return false;

  std::ifstream in(foundPath);
  if ( !Check(in.is_open(), "Unable to open THIRD_PARTY_LICENSES.txt") )
    return false;

  const std::string text(( std::istreambuf_iterator<char>(in) ), std::istreambuf_iterator<char>());
  const std::vector<const char *> requiredNotices = {
    "GLFW",
    "GLM",
    "Dear ImGui",
    "ImGuizmo",
    "nlohmann/json",
    "stb",
    "tinygltf",
    "tinyobjloader",
    "volk",
    "VulkanMemoryAllocator",
    "Jolt Physics",
    "miniaudio",
    "ENet",
    "miniupnpc"
  };

  bool ok = true;
  for ( const char * name : requiredNotices )
  {
    if ( !Check(text.find(name) != std::string::npos, ( std::string("Missing license notice for: ") + name ).c_str()) )
      ok = false;
  }

  // Verify Vfs::NormalizePath handles Windows/POSIX edge cases
  ok = ok && Check(Assets::Vfs::NormalizePath(".\\textures\\\\checker.png") == "textures/checker.png", "Vfs::NormalizePath failed");
  ok = ok && Check(Assets::Vfs::NormalizePath("/./assets/./a.txt") == "assets/a.txt", "Vfs::NormalizePath leading/internal dot collapse failed");
  ok = ok && Check(!Gpu::ShaderPack::GetEngineShaderManifest(true).empty(), "ShaderPack manifest must be non-empty");

  return ok;
}

} // namespace RTRT::Tests
