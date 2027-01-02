#include "RTRT/Gpu/ShaderPack.h"

#include "RTRT/Assets/Vfs.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace RTRT::Gpu
{

namespace
{

constexpr uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr uint64_t kFnvPrime       = 1099511628211ULL;

std::string NormalizeShaderPath( const std::string & iPath )
{
  std::string out = iPath;
  for ( char & c : out )
  {
    if ( c == '\\' )
      c = '/';
  }

  // Collapse duplicate slashes
  std::string collapsed;
  collapsed.reserve(out.size());
  bool prevSlash = false;
  for ( char c : out )
  {
    if ( c == '/' )
    {
      if ( prevSlash )
        continue;
      prevSlash = true;
    }
    else
    {
      prevSlash = false;
    }
    collapsed.push_back(c);
  }
  out = std::move(collapsed);

  // Strip leading "./"
  while ( ( out.size() >= 2u ) && ( out[0] == '.' ) && ( out[1] == '/' ) )
    out.erase(0u, 2u);

  // Canonicalize absolute/prefixed paths starting from "Shaders/"
  const size_t shadersPos = out.find("Shaders/");
  if ( shadersPos != std::string::npos )
    out = out.substr(shadersPos);

  return out;
}

const char * StageToString( ShaderStage iStage )
{
  switch ( iStage )
  {
    case ShaderStage::Vertex:        return "vs";
    case ShaderStage::Fragment:      return "fs";
    case ShaderStage::Compute:       return "cs";
    case ShaderStage::RayGeneration: return "rgen";
    case ShaderStage::Miss:          return "rmiss";
    case ShaderStage::ClosestHit:    return "rchit";
    case ShaderStage::AnyHit:        return "rahit";
    case ShaderStage::Intersection:  return "rint";
    default:                         return "unknown";
  }
}

const char * FormatToString( ShaderBinaryFormat iFormat )
{
  return ( iFormat == ShaderBinaryFormat::MetalSource ) ? "metal" : "spirv";
}

void WriteU8( std::ofstream & ioOut, uint8_t iVal )
{
  ioOut.write(reinterpret_cast<const char *>(&iVal), 1);
}

void WriteU32( std::ofstream & ioOut, uint32_t iVal )
{
  const uint8_t b[4] = {
    static_cast<uint8_t>( iVal        & 0xFFu),
    static_cast<uint8_t>((iVal >> 8)  & 0xFFu),
    static_cast<uint8_t>((iVal >> 16) & 0xFFu),
    static_cast<uint8_t>((iVal >> 24) & 0xFFu)
  };
  ioOut.write(reinterpret_cast<const char *>(b), 4);
}

void WriteU64( std::ofstream & ioOut, uint64_t iVal )
{
  uint8_t b[8];
  for ( int i = 0; i < 8; ++i )
    b[i] = static_cast<uint8_t>((iVal >> (i * 8)) & 0xFFu);
  ioOut.write(reinterpret_cast<const char *>(b), 8);
}

void WriteString( std::ofstream & ioOut, const std::string & iStr )
{
  WriteU32(ioOut, static_cast<uint32_t>(iStr.size()));
  if ( !iStr.empty() )
    ioOut.write(iStr.data(), static_cast<std::streamsize>(iStr.size()));
}

class MemoryReader
{
public:
  MemoryReader( const uint8_t * iData, size_t iSize )
    : _Data(iData), _Size(iSize)
  {
  }

  bool ReadBytes( void * oDst, size_t iCount )
  {
    if ( iCount > ( _Size - _Offset ) )
      return false;
    if ( iCount > 0u )
      std::memcpy(oDst, _Data + _Offset, iCount);
    _Offset += iCount;
    return true;
  }

  bool ReadU8( uint8_t & oVal )
  {
    return ReadBytes(&oVal, 1u);
  }

  bool ReadU32( uint32_t & oVal )
  {
    uint8_t b[4];
    if ( !ReadBytes(b, 4u) )
      return false;
    oVal = (static_cast<uint32_t>(b[0]))
         | (static_cast<uint32_t>(b[1]) << 8)
         | (static_cast<uint32_t>(b[2]) << 16)
         | (static_cast<uint32_t>(b[3]) << 24);
    return true;
  }

  bool ReadU64( uint64_t & oVal )
  {
    uint8_t b[8];
    if ( !ReadBytes(b, 8u) )
      return false;
    uint64_t v = 0u;
    for ( int i = 0; i < 8; ++i )
      v |= static_cast<uint64_t>(b[i]) << (i * 8);
    oVal = v;
    return true;
  }

  bool ReadString( std::string & oStr, uint32_t iMaxLen = 16u * 1024u * 1024u )
  {
    uint32_t len = 0u;
    if ( !ReadU32(len) || ( len > iMaxLen ) || ( len > ( _Size - _Offset ) ) )
      return false;
    oStr.resize(len);
    return ( len == 0u ) || ReadBytes(oStr.data(), len);
  }

private:
  const uint8_t * _Data   = nullptr;
  size_t          _Size   = 0u;
  size_t          _Offset = 0u;
};

} // namespace

// ----------------------------------------------------------------------------
// Key Construction & Hashing
// ----------------------------------------------------------------------------
uint64_t ShaderPack::ComputeKeyHash( const std::string & iCanonicalKey )
{
  uint64_t h = kFnvOffsetBasis;
  for ( unsigned char c : iCanonicalKey )
  {
    h ^= static_cast<uint64_t>(c);
    h *= kFnvPrime;
  }
  return h;
}

std::string ShaderPack::BuildCanonicalKey( const SlangCompileRequest & iRequest )
{
  const std::string pathPart = !iRequest._FilePath.empty()
    ? NormalizeShaderPath(iRequest._FilePath)
    : ( "inline:" + iRequest._ModuleName );

  std::vector<SlangMacro> sortedMacros = iRequest._Macros;
  std::sort(sortedMacros.begin(), sortedMacros.end(),
    []( const SlangMacro & iA, const SlangMacro & iB ) {
      if ( iA._Name != iB._Name )
        return iA._Name < iB._Name;
      return iA._Value < iB._Value;
    });

  std::vector<SlangTypeConformance> sortedConf = iRequest._TypeConformances;
  std::sort(sortedConf.begin(), sortedConf.end(),
    []( const SlangTypeConformance & iA, const SlangTypeConformance & iB ) {
      if ( iA._InterfaceTypeName != iB._InterfaceTypeName )
        return iA._InterfaceTypeName < iB._InterfaceTypeName;
      if ( iA._ConcreteTypeName != iB._ConcreteTypeName )
        return iA._ConcreteTypeName < iB._ConcreteTypeName;
      return iA._ConformanceId < iB._ConformanceId;
    });

  std::ostringstream ss;
  ss << pathPart
     << "|" << iRequest._EntryPoint
     << "|" << StageToString(iRequest._Stage)
     << "|" << FormatToString(iRequest._TargetFormat);

  for ( const SlangMacro & m : sortedMacros )
    ss << "|M:" << m._Name << "=" << m._Value;

  for ( const SlangTypeConformance & tc : sortedConf )
    ss << "|TC:" << tc._InterfaceTypeName << ":" << tc._ConcreteTypeName << "=" << tc._ConformanceId;

  return ss.str();
}

// ----------------------------------------------------------------------------
// Authoritative Engine Shader Manifest
// ----------------------------------------------------------------------------
std::vector<ShaderManifestEntry> ShaderPack::GetEngineShaderManifest( bool iIncludeHwRayQuery )
{
  std::vector<ShaderManifestEntry> out;

  const std::vector<std::string> corePaths     = { "Shaders/Slang/Core" };
  const std::vector<std::string> defPaths      = { "Shaders/Slang/Core", "Shaders/Slang/Deferred", "Shaders/Slang/Sky" };
  const std::vector<std::string> ptPaths       = { "Shaders/Slang/Core", "Shaders/Slang/PathTracer", "Shaders/Slang/Sky" };
  const std::vector<std::string> postPaths     = { "Shaders/Slang/Core", "Shaders/Slang/PostProcess" };
  const std::vector<std::string> oceanPaths    = { "Shaders/Slang/Ocean", "Shaders/Slang/Core" };
  const std::vector<std::string> skyPaths      = { "Shaders/Slang/Sky", "Shaders/Slang/Core" };

  auto add = [&]( const char * iFile, const char * iEntry, ShaderStage iStage, const std::vector<std::string> & iSearch, std::vector<SlangMacro> iMacros = {} ) {
    ShaderManifestEntry e;
    e._FilePath    = iFile;
    e._EntryPoint  = iEntry;
    e._Stage       = iStage;
    e._SearchPaths = iSearch;
    e._Macros      = std::move(iMacros);
    out.push_back(std::move(e));
  };

  // GpuScene
  add("Shaders/Slang/Core/Skinning.slang", "CSMain", ShaderStage::Compute, corePaths);

  // PostProcess & Editor Passes
  add("Shaders/Slang/PostProcess/DebugDraw.slang", "VSMain", ShaderStage::Vertex, postPaths);
  add("Shaders/Slang/PostProcess/DebugDraw.slang", "FSMain", ShaderStage::Fragment, postPaths);
  add("Shaders/Slang/PostProcess/FullscreenBlit.slang", "VSMain", ShaderStage::Vertex, postPaths);
  add("Shaders/Slang/PostProcess/FullscreenBlit.slang", "FSMain", ShaderStage::Fragment, postPaths);
  add("Shaders/Slang/PostProcess/SelectionMask.slang", "VSMain", ShaderStage::Vertex, postPaths);
  add("Shaders/Slang/PostProcess/SelectionMask.slang", "FSMain", ShaderStage::Fragment, postPaths);
  add("Shaders/Slang/PostProcess/SelectionOutline.slang", "VSMain", ShaderStage::Vertex, postPaths);
  add("Shaders/Slang/PostProcess/SelectionOutline.slang", "FSMain", ShaderStage::Fragment, postPaths);
  add("Shaders/Slang/PostProcess/SunShafts.slang", "VSMain", ShaderStage::Vertex, postPaths);
  add("Shaders/Slang/PostProcess/SunShafts.slang", "FSMask", ShaderStage::Fragment, postPaths);
  add("Shaders/Slang/PostProcess/SunShafts.slang", "FSComposite", ShaderStage::Fragment, postPaths);

  // Deferred Pipeline
  add("Shaders/Slang/Deferred/SunShadow.slang", "VSMain", ShaderStage::Vertex, defPaths);
  add("Shaders/Slang/Deferred/SunShadow.slang", "FSMain", ShaderStage::Fragment, defPaths);
  add("Shaders/Slang/Deferred/GBuffer.slang", "VSMain", ShaderStage::Vertex, defPaths);
  add("Shaders/Slang/Deferred/GBuffer.slang", "FSMain", ShaderStage::Fragment, defPaths);
  add("Shaders/Slang/Deferred/GBuffer.slang", "VSBlur", ShaderStage::Vertex, defPaths);
  add("Shaders/Slang/Deferred/GBuffer.slang", "FSBlur", ShaderStage::Fragment, defPaths);
  add("Shaders/Slang/Deferred/Lighting.slang", "VSMain", ShaderStage::Vertex, defPaths);
  add("Shaders/Slang/Deferred/Lighting.slang", "FSMain", ShaderStage::Fragment, defPaths);
  add("Shaders/Slang/Deferred/PostProcess.slang", "VSMain", ShaderStage::Vertex, defPaths);
  add("Shaders/Slang/Deferred/PostProcess.slang", "FSMain", ShaderStage::Fragment, defPaths);
  add("Shaders/Slang/Deferred/PackDlssGuides.slang", "VSMain", ShaderStage::Vertex, defPaths);
  add("Shaders/Slang/Deferred/PackDlssGuides.slang", "FSMain", ShaderStage::Fragment, defPaths);
  add("Shaders/Slang/Deferred/Decals.slang", "VSMain", ShaderStage::Vertex, defPaths);
  add("Shaders/Slang/Deferred/Decals.slang", "FSMain", ShaderStage::Fragment, defPaths);
  add("Shaders/Slang/Deferred/Particles.slang", "BillboardVSMain", ShaderStage::Vertex, defPaths);
  add("Shaders/Slang/Deferred/Particles.slang", "BillboardFSMain", ShaderStage::Fragment, defPaths);
  add("Shaders/Slang/Deferred/Particles.slang", "MeshVSMain", ShaderStage::Vertex, defPaths);
  add("Shaders/Slang/Deferred/Particles.slang", "MeshFSMain", ShaderStage::Fragment, defPaths);
  add("Shaders/Slang/Deferred/HybridTemporal.slang", "CSMain", ShaderStage::Compute, defPaths);
  add("Shaders/Slang/Deferred/HybridDenoiser.slang", "CSMain", ShaderStage::Compute, defPaths);
  add("Shaders/Slang/Deferred/OceanWater.slang", "CopyVSMain", ShaderStage::Vertex, defPaths);
  add("Shaders/Slang/Deferred/OceanWater.slang", "CopyFSMain", ShaderStage::Fragment, defPaths);
  add("Shaders/Slang/Deferred/OceanWater.slang", "VSMain", ShaderStage::Vertex, defPaths);
  add("Shaders/Slang/Deferred/OceanWater.slang", "FSMain", ShaderStage::Fragment, defPaths);

  // Dual-RT Deferred variants
  add("Shaders/Slang/Deferred/TransparentForward.slang", "VSMain", ShaderStage::Vertex, defPaths, { { "USE_HW_RAY_QUERY", "0" } });
  add("Shaders/Slang/Deferred/TransparentForward.slang", "FSMain", ShaderStage::Fragment, defPaths, { { "USE_HW_RAY_QUERY", "0" } });
  add("Shaders/Slang/Deferred/HybridRTShadows.slang", "CSMain", ShaderStage::Compute, defPaths, { { "USE_HW_RAY_QUERY", "0" } });
  add("Shaders/Slang/Deferred/HybridRTReflectionsGI.slang", "CSMain", ShaderStage::Compute, defPaths, { { "USE_HW_RAY_QUERY", "0" } });
  if ( iIncludeHwRayQuery )
  {
    add("Shaders/Slang/Deferred/TransparentForward.slang", "VSMain", ShaderStage::Vertex, defPaths, { { "USE_HW_RAY_QUERY", "1" } });
    add("Shaders/Slang/Deferred/TransparentForward.slang", "FSMain", ShaderStage::Fragment, defPaths, { { "USE_HW_RAY_QUERY", "1" } });
    add("Shaders/Slang/Deferred/HybridRTShadows.slang", "CSMain", ShaderStage::Compute, defPaths, { { "USE_HW_RAY_QUERY", "1" } });
    add("Shaders/Slang/Deferred/HybridRTReflectionsGI.slang", "CSMain", ShaderStage::Compute, defPaths, { { "USE_HW_RAY_QUERY", "1" } });
  }

  // Ocean Simulation
  add("Shaders/Slang/Ocean/OceanSpectrumInit.slang", "CSMain", ShaderStage::Compute, oceanPaths);
  add("Shaders/Slang/Ocean/OceanSpectrumTime.slang", "CSMain", ShaderStage::Compute, oceanPaths);
  add("Shaders/Slang/Ocean/OceanFFT.slang", "CSMain", ShaderStage::Compute, oceanPaths);
  add("Shaders/Slang/Ocean/OceanCombine.slang", "VSMain", ShaderStage::Vertex, oceanPaths);
  add("Shaders/Slang/Ocean/OceanCombine.slang", "FSMain", ShaderStage::Fragment, oceanPaths);

  // Sky Atmosphere
  add("Shaders/Slang/Sky/SkyTransmittanceLut.slang", "VSMain", ShaderStage::Vertex, skyPaths);
  add("Shaders/Slang/Sky/SkyTransmittanceLut.slang", "FSMain", ShaderStage::Fragment, skyPaths);
  add("Shaders/Slang/Sky/SkyMultiScatLut.slang", "VSMain", ShaderStage::Vertex, skyPaths);
  add("Shaders/Slang/Sky/SkyMultiScatLut.slang", "FSMain", ShaderStage::Fragment, skyPaths);
  add("Shaders/Slang/Sky/SkyViewLut.slang", "VSMain", ShaderStage::Vertex, skyPaths);
  add("Shaders/Slang/Sky/SkyViewLut.slang", "FSMain", ShaderStage::Fragment, skyPaths);
  add("Shaders/Slang/Sky/SkyAerialPerspectiveLut.slang", "VSMain", ShaderStage::Vertex, skyPaths);
  add("Shaders/Slang/Sky/SkyAerialPerspectiveLut.slang", "FSMain", ShaderStage::Fragment, skyPaths);
  add("Shaders/Slang/Sky/SkyLightBake.slang", "CSMain", ShaderStage::Compute, skyPaths);
  add("Shaders/Slang/Sky/SkyLightCdfBuild.slang", "CSRowPrefixSum", ShaderStage::Compute, skyPaths);
  add("Shaders/Slang/Sky/SkyLightCdfBuild.slang", "CSFinalizeCdf", ShaderStage::Compute, skyPaths);

  // Path Tracer Pipeline
  add("Shaders/Slang/PathTracer/PathTraceCompute.slang", "CSMain", ShaderStage::Compute, ptPaths, { { "USE_HW_RAY_QUERY", "0" } });
  if ( iIncludeHwRayQuery )
    add("Shaders/Slang/PathTracer/PathTraceCompute.slang", "CSMain", ShaderStage::Compute, ptPaths, { { "USE_HW_RAY_QUERY", "1" } });
  add("Shaders/Slang/PathTracer/DenoiseCompute.slang", "CSMain", ShaderStage::Compute, ptPaths);
  add("Shaders/Slang/PathTracer/PresentAccum.slang", "VSMain", ShaderStage::Vertex, ptPaths);
  add("Shaders/Slang/PathTracer/PresentAccum.slang", "FSMain", ShaderStage::Fragment, ptPaths);
  add("Shaders/Slang/PathTracer/PackDlssGuides.slang", "VSMain", ShaderStage::Vertex, ptPaths);
  add("Shaders/Slang/PathTracer/PackDlssGuides.slang", "FSMain", ShaderStage::Fragment, ptPaths);

  return out;
}

// ----------------------------------------------------------------------------
// Entry Management & Serialization
// ----------------------------------------------------------------------------
void ShaderPack::AddBlob( const std::string & iCanonicalKey, const ShaderBlob & iBlob )
{
  _Entries[iCanonicalKey] = iBlob;
}

bool ShaderPack::FindBlob( const std::string & iCanonicalKey, ShaderBlob & oBlob ) const
{
  const auto it = _Entries.find(iCanonicalKey);
  if ( it == _Entries.end() )
    return false;
  oBlob = it->second;
  return true;
}

void ShaderPack::Clear()
{
  _Entries.clear();
}

bool ShaderPack::SaveToFile( const std::string & iFilePath, std::string * oError ) const
{
  const std::filesystem::path outPath(iFilePath);
  if ( outPath.has_parent_path() )
  {
    std::error_code ec;
    std::filesystem::create_directories(outPath.parent_path(), ec);
  }

  std::ofstream out(iFilePath, std::ios::binary | std::ios::trunc);
  if ( !out.is_open() )
  {
    if ( oError )
      *oError = "ShaderPack::SaveToFile failed: unable to create '" + iFilePath + "'.";
    return false;
  }

  out.write(kMagic, 8);
  WriteU32(out, kVersion);
  WriteU32(out, static_cast<uint32_t>(_Entries.size()));

  std::vector<std::string> keys;
  keys.reserve(_Entries.size());
  for ( const auto & kv : _Entries )
    keys.push_back(kv.first);
  std::sort(keys.begin(), keys.end());

  for ( const std::string & key : keys )
  {
    const ShaderBlob & blob = _Entries.at(key);
    WriteU64(out, ComputeKeyHash(key));
    WriteString(out, key);

    WriteU8(out, static_cast<uint8_t>(blob._Format));
    WriteString(out, blob._EntryPoint);
    WriteU32(out, blob._ThreadgroupSize[0]);
    WriteU32(out, blob._ThreadgroupSize[1]);
    WriteU32(out, blob._ThreadgroupSize[2]);
    WriteU32(out, blob._BindlessBufferIndex);
    WriteU32(out, blob._PushConstantBufferIndex);

    WriteU32(out, static_cast<uint32_t>(blob._Spirv.size()));
    if ( !blob._Spirv.empty() )
      out.write(reinterpret_cast<const char *>(blob._Spirv.data()),
                static_cast<std::streamsize>(blob._Spirv.size() * sizeof(uint32_t)));

    WriteString(out, blob._MetalSource);
  }

  out.flush();
  if ( !out.good() )
  {
    if ( oError )
      *oError = "ShaderPack::SaveToFile failed: write error on '" + iFilePath + "'.";
    return false;
  }

  return true;
}

bool ShaderPack::LoadFromFile( const std::string & iFilePath, std::string * oError )
{
  std::vector<uint8_t> bytes;
  if ( Assets::Vfs::Get().ReadBytes(iFilePath, bytes) && !bytes.empty() )
    return LoadFromMemory(bytes.data(), bytes.size(), oError);

  std::ifstream in(iFilePath, std::ios::binary | std::ios::ate);
  if ( !in.is_open() )
  {
    if ( oError )
      *oError = "ShaderPack::LoadFromFile failed: unable to open '" + iFilePath + "'.";
    return false;
  }

  const std::streamoff sizeOff = in.tellg();
  if ( sizeOff < 16 )
  {
    if ( oError )
      *oError = "ShaderPack::LoadFromFile failed: file '" + iFilePath + "' is too small.";
    return false;
  }

  bytes.resize(static_cast<size_t>(sizeOff));
  in.seekg(0, std::ios::beg);
  if ( !in.read(reinterpret_cast<char *>(bytes.data()), sizeOff) )
  {
    if ( oError )
      *oError = "ShaderPack::LoadFromFile failed: read error on '" + iFilePath + "'.";
    return false;
  }

  return LoadFromMemory(bytes.data(), bytes.size(), oError);
}

bool ShaderPack::LoadFromMemory( const uint8_t * iData, size_t iSize, std::string * oError )
{
  if ( !iData || ( iSize < 16u ) )
  {
    if ( oError )
      *oError = "ShaderPack::LoadFromMemory failed: buffer too small.";
    return false;
  }

  MemoryReader reader(iData, iSize);
  char magic[8] = {};
  if ( !reader.ReadBytes(magic, 8u) || ( std::memcmp(magic, kMagic, 8u) != 0 ) )
  {
    if ( oError )
      *oError = "ShaderPack::LoadFromMemory failed: invalid magic header.";
    return false;
  }

  uint32_t version    = 0u;
  uint32_t entryCount = 0u;
  if ( !reader.ReadU32(version) || !reader.ReadU32(entryCount) )
  {
    if ( oError )
      *oError = "ShaderPack::LoadFromMemory failed: truncated header.";
    return false;
  }

  if ( version != kVersion )
  {
    if ( oError )
      *oError = "ShaderPack::LoadFromMemory failed: unsupported version.";
    return false;
  }

  std::unordered_map<std::string, ShaderBlob> entries;
  entries.reserve(entryCount);

  for ( uint32_t i = 0u; i < entryCount; ++i )
  {
    uint64_t keyHash = 0u;
    std::string key;
    if ( !reader.ReadU64(keyHash) || !reader.ReadString(key, 64u * 1024u) )
    {
      if ( oError )
        *oError = "ShaderPack::LoadFromMemory failed: truncated entry key.";
      return false;
    }

    if ( ComputeKeyHash(key) != keyHash )
    {
      if ( oError )
        *oError = "ShaderPack::LoadFromMemory failed: key hash mismatch for '" + key + "'.";
      return false;
    }

    uint8_t fmt = 0u;
    ShaderBlob blob;
    if ( !reader.ReadU8(fmt)
      || !reader.ReadString(blob._EntryPoint, 1024u)
      || !reader.ReadU32(blob._ThreadgroupSize[0])
      || !reader.ReadU32(blob._ThreadgroupSize[1])
      || !reader.ReadU32(blob._ThreadgroupSize[2])
      || !reader.ReadU32(blob._BindlessBufferIndex)
      || !reader.ReadU32(blob._PushConstantBufferIndex) )
    {
      if ( oError )
        *oError = "ShaderPack::LoadFromMemory failed: truncated blob metadata.";
      return false;
    }
    blob._Format = static_cast<ShaderBinaryFormat>(fmt);

    uint32_t spirvWords = 0u;
    if ( !reader.ReadU32(spirvWords) )
    {
      if ( oError )
        *oError = "ShaderPack::LoadFromMemory failed: truncated SPIR-V count.";
      return false;
    }
    if ( spirvWords > 0u )
    {
      const size_t spirvBytes = static_cast<size_t>(spirvWords) * sizeof(uint32_t);
      blob._Spirv.resize(spirvWords);
      if ( !reader.ReadBytes(blob._Spirv.data(), spirvBytes) )
      {
        if ( oError )
          *oError = "ShaderPack::LoadFromMemory failed: truncated SPIR-V payload.";
        return false;
      }
    }

    if ( !reader.ReadString(blob._MetalSource, 64u * 1024u * 1024u) )
    {
      if ( oError )
        *oError = "ShaderPack::LoadFromMemory failed: truncated MetalSource payload.";
      return false;
    }

    entries[std::move(key)] = std::move(blob);
  }

  _Entries = std::move(entries);
  return true;
}

} // namespace RTRT::Gpu
