#ifndef _RTRT_Gpu_SlangCompiler_
#define _RTRT_Gpu_SlangCompiler_

#include "RTRT/Gpu/GpuTypes.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace RTRT
{
namespace Gpu
{

class ShaderPack;

// ----------------------------------------------------------------------------
// Shader Compilation Types (Slang headers remain strictly private)
// ----------------------------------------------------------------------------

enum class ShaderStage : uint8_t
{
  Vertex = 0,
  Fragment,
  Compute,
  RayGeneration,
  Miss,
  ClosestHit,
  AnyHit,
  Intersection
};

struct SlangMacro
{
  std::string _Name;
  std::string _Value;
};

struct SlangTypeConformance
{
  std::string _InterfaceTypeName;
  std::string _ConcreteTypeName;
  int32_t     _ConformanceId = -1;
};

struct SlangCompileRequest
{
  std::string                       _ModuleName;
  std::string                       _FilePath;
  std::string                       _SourceCode;
  std::string                       _EntryPoint        = "main";
  ShaderStage                       _Stage             = ShaderStage::Compute;
#if defined(RTRT_GPU_BACKEND_METAL) && RTRT_GPU_BACKEND_METAL
  ShaderBinaryFormat                _TargetFormat      = ShaderBinaryFormat::MetalSource;
#else
  ShaderBinaryFormat                _TargetFormat      = ShaderBinaryFormat::Spirv;
#endif
  std::string                       _Profile           = "spirv_1_6";
  std::vector<std::string>          _SearchPaths;
  std::vector<SlangMacro>           _Macros;
  std::vector<SlangTypeConformance> _TypeConformances;
  bool                              _EmitSpirvDirectly = true;
  bool                              _DebugInfo         = false;
};

struct SlangCompileResult
{
  bool                  _Success = false;
  std::vector<uint32_t> _Spirv;
  ShaderBlob            _Blob;
  std::string           _Diagnostics;

  const ShaderBlob & ToShaderBlob() const { return _Blob; }
};

// ----------------------------------------------------------------------------
// SlangCompiler
// ----------------------------------------------------------------------------

class SlangCompiler
{
public:

  static constexpr uint32_t kSpirvMagic = 0x07230203u;

  SlangCompiler();
  ~SlangCompiler();

  SlangCompiler( const SlangCompiler & ) = delete;
  SlangCompiler & operator=( const SlangCompiler & ) = delete;

  SlangCompiler( SlangCompiler && iOther ) noexcept;
  SlangCompiler & operator=( SlangCompiler && iOther ) noexcept;

  static bool IsAvailable();
  static bool HasValidSpirvHeader( const std::vector<uint32_t> & iSpirv );

  bool Initialize( std::string * oError = nullptr );
  void Shutdown();
  bool IsInitialized() const;

  // Offline ShaderPack integration (zero-Slang boot when live compile is disabled)
  bool LoadShaderPack( const std::string & iFilePath, std::string * oError = nullptr );
  void SetShaderPack( std::shared_ptr<const ShaderPack> iPack );
  void SetAllowLiveCompile( bool iAllow );
  bool GetAllowLiveCompile() const;

  static void SetGlobalShaderPack( std::shared_ptr<const ShaderPack> iPack );
  static std::shared_ptr<const ShaderPack> GetGlobalShaderPack();

  SlangCompileResult Compile( const SlangCompileRequest & iRequest ) const;

  SlangCompileResult CompileFile(
    const std::string &              iFilePath,
    const std::string &              iEntryPoint,
    ShaderStage                      iStage,
    const std::vector<std::string> & iSearchPaths = {},
    const std::vector<SlangMacro> &  iMacros      = {} ) const;

  SlangCompileResult CompileSource(
    const std::string &              iModuleName,
    const std::string &              iSourceCode,
    const std::string &              iEntryPoint,
    ShaderStage                      iStage,
    const std::vector<std::string> & iSearchPaths = {},
    const std::vector<SlangMacro> &  iMacros      = {} ) const;

private:

  struct Impl;
  std::unique_ptr<Impl> _Impl;
};

} // namespace Gpu
} // namespace RTRT

#endif // _RTRT_Gpu_SlangCompiler_
