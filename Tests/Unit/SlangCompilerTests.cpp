#include "Unit/SlangCompilerTests.h"

#include "RTRT/Gpu/SlangCompiler.h"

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

  if ( !csRes._Success || !Gpu::SlangCompiler::HasValidSpirvHeader(csRes._Spirv) )
  {
    std::cerr << "Unit test failed: inline compute Slang compilation failed: " << csRes._Diagnostics << std::endl;
    return false;
  }

  const Gpu::SlangCompileResult vsRes = compiler.CompileFile(
    "Shaders/Slang/PostProcess/FullscreenBlit.slang",
    "VSMain",
    Gpu::ShaderStage::Vertex);
  if ( !vsRes._Success || !Gpu::SlangCompiler::HasValidSpirvHeader(vsRes._Spirv) )
  {
    std::cerr << "Unit test failed: FullscreenBlit.slang VSMain failed: " << vsRes._Diagnostics << std::endl;
    return false;
  }

  const Gpu::SlangCompileResult fsRes = compiler.CompileFile(
    "Shaders/Slang/PostProcess/FullscreenBlit.slang",
    "FSMain",
    Gpu::ShaderStage::Fragment);
  if ( !fsRes._Success || !Gpu::SlangCompiler::HasValidSpirvHeader(fsRes._Spirv) )
  {
    std::cerr << "Unit test failed: FullscreenBlit.slang FSMain failed: " << fsRes._Diagnostics << std::endl;
    return false;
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

  if ( !hwRes._Success || !Gpu::SlangCompiler::HasValidSpirvHeader(hwRes._Spirv) )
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

  if ( !computeRes._Success || !Gpu::SlangCompiler::HasValidSpirvHeader(computeRes._Spirv) )
  {
    std::cerr << "Unit test failed: Slang interface Compute variant failed: " << computeRes._Diagnostics << std::endl;
    return false;
  }

  if ( hwRes._Spirv == computeRes._Spirv )
  {
    std::cerr << "Unit test failed: specialized Slang variants produced identical SPIR-V." << std::endl;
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
