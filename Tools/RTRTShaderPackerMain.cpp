#include <RTRT/Gpu/ShaderPack.h>
#include <RTRT/Gpu/SlangCompiler.h>

#include <iostream>
#include <string>

// ----------------------------------------------------------------------------
// RTRTShaderPacker
// Compiles all engine .slang shader variants into Shaders.rtrtpack.
// Usage: RTRTShaderPacker <output.rtrtpack> [--target spirv|metal] [--no-hw-rt]
// ----------------------------------------------------------------------------
int main( int argc, char ** argv )
{
  if ( argc < 2 )
  {
    std::cerr << "Usage: RTRTShaderPacker <output.rtrtpack> [--target spirv|metal] [--no-hw-rt]" << std::endl;
    return 1;
  }

  const std::string outPath = argv[1];
  RTRT::Gpu::ShaderBinaryFormat targetFormat = RTRT::Gpu::ShaderBinaryFormat::Spirv;
  bool includeHwRt = true;

  for ( int i = 2; i < argc; ++i )
  {
    const std::string arg = argv[i];
    if ( ( arg == "--target" ) && ( ( i + 1 ) < argc ) )
    {
      const std::string val = argv[++i];
      if ( val == "metal" )
        targetFormat = RTRT::Gpu::ShaderBinaryFormat::MetalSource;
      else if ( val == "spirv" )
        targetFormat = RTRT::Gpu::ShaderBinaryFormat::Spirv;
      else
      {
        std::cerr << "RTRTShaderPacker: unknown target '" << val << "' (expected spirv or metal)." << std::endl;
        return 1;
      }
    }
    else if ( arg == "--no-hw-rt" )
    {
      includeHwRt = false;
    }
  }

  RTRT::Gpu::SlangCompiler compiler;
  std::string err;
  if ( !compiler.Initialize(&err) )
  {
    std::cerr << "RTRTShaderPacker: failed to initialize SlangCompiler: " << err << std::endl;
    return 1;
  }

  const auto manifest = RTRT::Gpu::ShaderPack::GetEngineShaderManifest(
    includeHwRt && ( targetFormat == RTRT::Gpu::ShaderBinaryFormat::Spirv ));

  RTRT::Gpu::ShaderPack pack;
  size_t failures = 0u;

  for ( const auto & entry : manifest )
  {
    RTRT::Gpu::SlangCompileRequest req;
    req._FilePath     = entry._FilePath;
    req._EntryPoint   = entry._EntryPoint;
    req._Stage        = entry._Stage;
    req._TargetFormat = targetFormat;
    req._SearchPaths  = entry._SearchPaths;
    req._Macros       = entry._Macros;

    const auto res = compiler.Compile(req);
    if ( !res._Success )
    {
      std::cerr << "RTRTShaderPacker ERROR: " << entry._FilePath
                << " (" << entry._EntryPoint << "): " << res._Diagnostics << std::endl;
      ++failures;
      continue;
    }

    pack.AddBlob(RTRT::Gpu::ShaderPack::BuildCanonicalKey(req), res.ToShaderBlob());
  }

  if ( failures > 0u )
  {
    std::cerr << "RTRTShaderPacker: " << failures << " shader(s) failed to compile." << std::endl;
    return 1;
  }

  if ( !pack.SaveToFile(outPath, &err) )
  {
    std::cerr << "RTRTShaderPacker: failed to save pack: " << err << std::endl;
    return 1;
  }

  std::cout << "RTRTShaderPacker: compiled " << pack.GetEntryCount()
            << " shader blob(s) into '" << outPath << "'." << std::endl;
  return 0;
}
