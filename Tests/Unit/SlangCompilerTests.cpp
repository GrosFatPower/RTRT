#include "Unit/SlangCompilerTests.h"

#include "RTRT/Gpu/SlangCompiler.h"

#include <filesystem>
#include <iostream>
#include <string>

namespace RTRT
{
namespace Tests
{

// ----------------------------------------------------------------------------
// TestSlangCompileComputeAndFileSpirv
// ----------------------------------------------------------------------------

bool TestSlangCompileComputeAndFileSpirv()
{
  if ( !Gpu::SlangCompiler::IsAvailable() )
  {
    std::cerr << "Unit test failed: SlangCompiler::IsAvailable() returned false." << std::endl;
    return false;
  }

  Gpu::SlangCompiler compiler;
  std::string initErr;
  if ( !compiler.Initialize(&initErr) || !compiler.IsInitialized() )
  {
    std::cerr << "Unit test failed: SlangCompiler::Initialize failed: " << initErr << std::endl;
    return false;
  }

  const std::string computeSource = R"(
RWStructuredBuffer<float> gOut;

[shader("compute")]
[numthreads(64, 1, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  gOut[iTid.x] = float(iTid.x) * 2.0f;
}
)";

  const Gpu::SlangCompileResult csRes = compiler.CompileSource(
    "unit_test_compute",
    computeSource,
    "CSMain",
    Gpu::ShaderStage::Compute);

  auto hasValidOutput = []( const Gpu::SlangCompileResult & iRes ) -> bool {
    if ( !iRes._Success || !iRes._Blob.IsValid() )
      return false;
    if ( iRes._Blob._Format == Gpu::ShaderBinaryFormat::Spirv )
      return Gpu::SlangCompiler::HasValidSpirvHeader(iRes._Spirv);
    return !iRes._Blob._MetalSource.empty();
  };

  if ( !hasValidOutput(csRes) )
  {
    std::cerr << "Unit test failed: inline compute Slang compilation failed: " << csRes._Diagnostics << std::endl;
    return false;
  }

  const Gpu::SlangCompileResult vsRes = compiler.CompileFile(
    "Shaders/Slang/PostProcess/FullscreenBlit.slang",
    "VSMain",
    Gpu::ShaderStage::Vertex);
  if ( !hasValidOutput(vsRes) )
  {
    std::cerr << "Unit test failed: FullscreenBlit.slang VSMain failed: " << vsRes._Diagnostics << std::endl;
    return false;
  }

  const Gpu::SlangCompileResult fsRes = compiler.CompileFile(
    "Shaders/Slang/PostProcess/FullscreenBlit.slang",
    "FSMain",
    Gpu::ShaderStage::Fragment);
  if ( !hasValidOutput(fsRes) )
  {
    std::cerr << "Unit test failed: FullscreenBlit.slang FSMain failed: " << fsRes._Diagnostics << std::endl;
    return false;
  }

  // Dual-backend check: explicitly verify compiling GBuffer.slang to BOTH SPIR-V and Metal MSL
  {
    Gpu::SlangCompileRequest metalReq;
    metalReq._FilePath     = "Shaders/Slang/Deferred/GBuffer.slang";
    metalReq._EntryPoint   = "FSMain";
    metalReq._Stage        = Gpu::ShaderStage::Fragment;
    metalReq._TargetFormat = Gpu::ShaderBinaryFormat::MetalSource;
    metalReq._SearchPaths  = { "Shaders/Slang/Core", "Shaders/Slang/Deferred" };
    const Gpu::SlangCompileResult metalRes = compiler.Compile(metalReq);
    if ( !metalRes._Success || metalRes._Blob._MetalSource.empty() )
    {
      std::cerr << "Unit test failed: dual-backend Metal compile of GBuffer.slang failed: " << metalRes._Diagnostics << std::endl;
      return false;
    }

    Gpu::SlangCompileRequest spirvReq = metalReq;
    spirvReq._TargetFormat = Gpu::ShaderBinaryFormat::Spirv;
    const Gpu::SlangCompileResult spirvRes = compiler.Compile(spirvReq);
    if ( !spirvRes._Success || !Gpu::SlangCompiler::HasValidSpirvHeader(spirvRes._Spirv) )
    {
      std::cerr << "Unit test failed: dual-backend SPIR-V compile of GBuffer.slang failed: " << spirvRes._Diagnostics << std::endl;
      return false;
    }
  }

  // Verify CWD-independent resolution for both _FilePath and imported _SearchPaths modules
  // (e.g. when launching executables from Build/Release or system temp dir).
  {
    std::error_code ec;
    const std::filesystem::path prevCwd = std::filesystem::current_path(ec);
    const std::filesystem::path tempCwd = std::filesystem::temp_directory_path(ec);
    if ( !ec && !prevCwd.empty() && !tempCwd.empty() )
    {
      std::filesystem::current_path(tempCwd, ec);
      const Gpu::SlangCompileResult gbufVs = compiler.CompileFile(
        "Shaders/Slang/Deferred/GBuffer.slang",
        "VSMain",
        Gpu::ShaderStage::Vertex,
        { "Shaders/Slang/Core", "Shaders/Slang/Deferred" });
      std::filesystem::current_path(prevCwd, ec);

      if ( !hasValidOutput(gbufVs) )
      {
        std::cerr << "Unit test failed: CWD-independent GBuffer.slang compile failed: " << gbufVs._Diagnostics << std::endl;
        return false;
      }
    }
  }

  compiler.Shutdown();
  if ( compiler.IsInitialized() )
  {
    std::cerr << "Unit test failed: SlangCompiler::Shutdown did not clear initialized state." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestSlangInterfaceSpecialization
// ----------------------------------------------------------------------------

bool TestSlangInterfaceSpecialization()
{
  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  // Mirrors our Phase 4 dual-RT architecture: a shared Slang interface
  // implemented by two concrete backends selected via macro / specialization.
  const std::string ifaceSource = R"(
interface IRayQueryStub
{
  float EvalDistance( float iT );
};

struct HwStub : IRayQueryStub
{
  float EvalDistance( float iT ) { return iT * 0.5f; }
};

struct ComputeBvhStub : IRayQueryStub
{
  float EvalDistance( float iT ) { return iT + 1.0f; }
};

float TraceWithBackend<T : IRayQueryStub>( T iTracer, float iT )
{
  return iTracer.EvalDistance(iT);
}

RWStructuredBuffer<float> gResult;

[shader("compute")]
[numthreads(1, 1, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
#if USE_HW_STUB
  HwStub tracer;
#else
  ComputeBvhStub tracer;
#endif
  gResult[iTid.x] = TraceWithBackend(tracer, float(iTid.x));
}
)";

  const Gpu::SlangCompileResult hwRes = compiler.CompileSource(
    "iface_hw",
    ifaceSource,
    "CSMain",
    Gpu::ShaderStage::Compute,
    {},
    { { "USE_HW_STUB", "1" } });

  if ( !hwRes._Success || !hwRes._Blob.IsValid() )
  {
    std::cerr << "Unit test failed: Slang interface HW variant failed: " << hwRes._Diagnostics << std::endl;
    return false;
  }

  const Gpu::SlangCompileResult computeRes = compiler.CompileSource(
    "iface_compute",
    ifaceSource,
    "CSMain",
    Gpu::ShaderStage::Compute,
    {},
    { { "USE_HW_STUB", "0" } });

  if ( !computeRes._Success || !computeRes._Blob.IsValid() )
  {
    std::cerr << "Unit test failed: Slang interface Compute variant failed: " << computeRes._Diagnostics << std::endl;
    return false;
  }

  const bool identical = ( hwRes._Blob._Format == Gpu::ShaderBinaryFormat::MetalSource )
    ? ( hwRes._Blob._MetalSource == computeRes._Blob._MetalSource )
    : ( hwRes._Spirv == computeRes._Spirv );
  if ( identical )
  {
    std::cerr << "Unit test failed: specialized Slang variants produced identical output." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestSlangDiagnosticsOnError
// ----------------------------------------------------------------------------

bool TestSlangDiagnosticsOnError()
{
  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  const std::string brokenSource = R"(
[shader("compute")]
[numthreads(1, 1, 1)]
void CSMain()
{
  float x = undefined_symbol_that_does_not_exist + 1.0f;
}
)";

  const Gpu::SlangCompileResult res = compiler.CompileSource(
    "broken_shader",
    brokenSource,
    "CSMain",
    Gpu::ShaderStage::Compute);

  if ( res._Success || !res._Spirv.empty() || res._Diagnostics.empty() )
  {
    std::cerr << "Unit test failed: expected failure + diagnostics for broken Slang shader." << std::endl;
    return false;
  }

  return true;
}

} // namespace Tests
} // namespace RTRT
