#ifndef _RTRT_Gpu_ShaderPack_
#define _RTRT_Gpu_ShaderPack_

#include "RTRT/Gpu/SlangCompiler.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace RTRT::Gpu
{

// ----------------------------------------------------------------------------
// ShaderManifestEntry
// Describes a shader variant to pre-compile into Shaders.rtrtpack.
// ----------------------------------------------------------------------------
struct ShaderManifestEntry
{
  std::string              _FilePath;
  std::string              _EntryPoint;
  ShaderStage              _Stage = ShaderStage::Compute;
  std::vector<std::string> _SearchPaths;
  std::vector<SlangMacro>  _Macros;
};

// ----------------------------------------------------------------------------
// ShaderPack
// Binary archive ("RTRTSH01") storing pre-compiled Gpu::ShaderBlob entries
// (SPIR-V or MetalSource + reflected metadata) keyed by canonical request key.
// Enables zero-Slang offline Shipping boot.
// ----------------------------------------------------------------------------
class ShaderPack
{
public:
  static constexpr char     kMagic[8] = { 'R', 'T', 'R', 'T', 'S', 'H', '0', '1' };
  static constexpr uint32_t kVersion  = 1u;

  static std::string BuildCanonicalKey( const SlangCompileRequest & iRequest );
  static uint64_t ComputeKeyHash( const std::string & iCanonicalKey );

  static std::vector<ShaderManifestEntry> GetEngineShaderManifest( bool iIncludeHwRayQuery = true );

  void AddBlob( const std::string & iCanonicalKey, const ShaderBlob & iBlob );
  bool FindBlob( const std::string & iCanonicalKey, ShaderBlob & oBlob ) const;

  bool SaveToFile( const std::string & iFilePath, std::string * oError = nullptr ) const;
  bool LoadFromFile( const std::string & iFilePath, std::string * oError = nullptr );
  bool LoadFromMemory( const uint8_t * iData, size_t iSize, std::string * oError = nullptr );

  size_t GetEntryCount() const { return _Entries.size(); }
  void Clear();

private:
  std::unordered_map<std::string, ShaderBlob> _Entries;
};

} // namespace RTRT::Gpu

#endif /* _RTRT_Gpu_ShaderPack_ */
