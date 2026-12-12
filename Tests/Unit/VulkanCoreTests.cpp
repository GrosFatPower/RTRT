#include "Unit/VulkanCoreTests.h"

#include "RTRT/Gpu/CommandList.h"
#include "RTRT/Gpu/Device.h"
#include "RTRT/Gpu/RenderGraph.h"
#include "RTRT/Gpu/SlangCompiler.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace RTRT
{
namespace Tests
{

// ----------------------------------------------------------------------------
// TestVulkanHeadlessDeviceAndBuffers
// ----------------------------------------------------------------------------

bool TestVulkanHeadlessDeviceAndBuffers()
{
  if ( !Gpu::Device::IsVulkanAvailable() )
  {
    std::cerr << "Unit test failed: Vulkan loader is not available." << std::endl;
    return false;
  }

  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_UnitTest";
  ci._Headless = true;
  ci._EnableValidation = false;

  std::string err;
  if ( !device.Initialize(ci, &err) )
  {
    std::cerr << "Unit test failed: headless Vulkan Device::Initialize failed: " << err << std::endl;
    return false;
  }

  const Gpu::DeviceFeatures & feat = device.GetFeatures();
  std::cout << "Vulkan GPU: " << feat._DeviceName
            << " (API " << feat._ApiVersionMajor << "." << feat._ApiVersionMinor << "." << feat._ApiVersionPatch
            << ", HW RayQuery=" << ( feat._HasHardwareRayQuery ? "YES" : "NO" ) << ")" << std::endl;

  if ( ( feat._ApiVersionMajor < 1u )
    || ( ( feat._ApiVersionMajor == 1u ) && ( feat._ApiVersionMinor < 3u ) )
    || !feat._HasDynamicRendering
    || !feat._HasSynchronization2
    || !feat._HasBufferDeviceAddress
    || !feat._HasDescriptorIndexing )
  {
    std::cerr << "Unit test failed: GPU does not expose required Vulkan 1.3 core features." << std::endl;
    return false;
  }

  // Test GpuOnly buffer upload + BDA + readback
  constexpr uint32_t kCount = 64u;
  std::vector<float> srcData(kCount);
  for ( uint32_t i = 0; i < kCount; ++i )
    srcData[i] = static_cast<float>(i) * 1.5f - 10.0f;

  Gpu::BufferDesc bufDesc;
  bufDesc._Size = srcData.size() * sizeof(float);
  bufDesc._Usage = Gpu::BufferUsage::Storage | Gpu::BufferUsage::TransferSrc | Gpu::BufferUsage::TransferDst | Gpu::BufferUsage::ShaderDeviceAddress;
  bufDesc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;

  Gpu::BufferHandle buf = device.CreateBuffer(bufDesc, srcData.data());
  if ( !buf.IsValid() || ( device.GetBufferDeviceAddress(buf) == 0u ) )
  {
    std::cerr << "Unit test failed: CreateBuffer or GetBufferDeviceAddress failed." << std::endl;
    return false;
  }

  std::vector<float> readback(kCount, 0.0f);
  if ( !device.ReadbackBuffer(buf, readback.data(), readback.size() * sizeof(float)) )
  {
    std::cerr << "Unit test failed: ReadbackBuffer failed." << std::endl;
    return false;
  }

  for ( uint32_t i = 0; i < kCount; ++i )
  {
    if ( std::abs(readback[i] - srcData[i]) > 1e-6f )
    {
      std::cerr << "Unit test failed: buffer readback mismatch at index " << i << std::endl;
      return false;
    }
  }

  // Test bindless texture + sampler registration
  const uint32_t pixel = 0xFF804020u;
  Gpu::TextureDesc texDesc;
  texDesc._Width = 1;
  texDesc._Height = 1;
  texDesc._Format = Gpu::Format::RGBA8Unorm;
  texDesc._Usage = Gpu::TextureUsage::Sampled | Gpu::TextureUsage::TransferDst;

  Gpu::TextureHandle tex = device.CreateTexture(texDesc, &pixel, sizeof(pixel));
  Gpu::SamplerHandle samp = device.CreateSampler(Gpu::SamplerDesc{});

  if ( !tex.IsValid() || ( device.GetBindlessTextureIndex(tex) == Gpu::Device::kInvalidBindlessIndex )
    || !samp.IsValid() || ( device.GetBindlessSamplerIndex(samp) == Gpu::Device::kInvalidBindlessIndex ) )
  {
    std::cerr << "Unit test failed: bindless texture or sampler registration failed." << std::endl;
    return false;
  }

  device.DestroySampler(samp);
  device.DestroyTexture(tex);
  device.DestroyBuffer(buf);
  device.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// TestVulkanComputeDispatchSlang
// ----------------------------------------------------------------------------

bool TestVulkanComputeDispatchSlang()
{
  Gpu::SlangCompiler compiler;
  if ( !compiler.Initialize() )
    return false;

  const std::string shaderSrc = R"(
struct PushParams
{
  float * _Output;
  uint    _Count;
};

[[vk::push_constant]]
PushParams gPush;

[shader("compute")]
[numthreads(64, 1, 1)]
void CSMain( uint3 iTid : SV_DispatchThreadID )
{
  if ( iTid.x < gPush._Count )
    gPush._Output[iTid.x] = float(iTid.x) * 3.0f + 1.0f;
}
)";

  const Gpu::SlangCompileResult compiled = compiler.CompileSource(
    "vk_bda_compute_test",
    shaderSrc,
    "CSMain",
    Gpu::ShaderStage::Compute);
  if ( !compiled._Success )
  {
    std::cerr << "Unit test failed: Slang compilation failed: " << compiled._Diagnostics << std::endl;
    return false;
  }

  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_ComputeUnitTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  constexpr uint32_t kCount = 64u;
  Gpu::BufferDesc bufDesc;
  bufDesc._Size = kCount * sizeof(float);
  bufDesc._Usage = Gpu::BufferUsage::Storage | Gpu::BufferUsage::TransferSrc | Gpu::BufferUsage::ShaderDeviceAddress;
  bufDesc._MemoryUsage = Gpu::MemoryUsage::GpuOnly;
  Gpu::BufferHandle outBuf = device.CreateBuffer(bufDesc);

  struct PushParams
  {
    uint64_t _OutputAddr = 0;
    uint32_t _Count      = 0;
    uint32_t _Pad        = 0;
  };

  Gpu::ComputePipelineDesc pipeDesc;
  pipeDesc._Spirv = compiled._Spirv;
  pipeDesc._EntryPoint = "main";
  pipeDesc._PushConstantSize = sizeof(PushParams);
  pipeDesc._UseBindlessSet = false;

  std::string pipeErr;
  Gpu::PipelineHandle pipeline = device.CreateComputePipeline(pipeDesc, &pipeErr);
  if ( !pipeline.IsValid() )
  {
    std::cerr << "Unit test failed: CreateComputePipeline failed: " << pipeErr << std::endl;
    return false;
  }

  PushParams push;
  push._OutputAddr = device.GetBufferDeviceAddress(outBuf);
  push._Count = kCount;

  Gpu::RenderGraph graph;
  graph.ImportBuffer("OutBuf", outBuf, Gpu::ResourceState::Undefined);
  graph.AddComputePass(
    "ComputeLinearRamp",
    { Gpu::PassResourceAccess::WriteBuffer(outBuf, Gpu::ResourceState::StorageReadWrite) },
    [&]( Gpu::CommandList & ioCmd ) {
      ioCmd.BindPipeline(pipeline);
      ioCmd.PushConstants(pipeline, &push, sizeof(push));
      ioCmd.Dispatch(1, 1, 1);
    });
  graph.AddTransferPass(
    "PrepareReadback",
    { Gpu::PassResourceAccess::ReadBuffer(outBuf, Gpu::ResourceState::TransferSrc) },
    []( Gpu::CommandList & ) {});
  graph.Compile();

  const bool execOk = device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
    graph.Execute(device, ioCmd, true);
  });
  if ( !execOk )
  {
    std::cerr << "Unit test failed: ExecuteImmediate for compute dispatch failed." << std::endl;
    return false;
  }

  graph.CollectTimestamps(device);

  std::vector<float> results(kCount, 0.0f);
  if ( !device.ReadbackBuffer(outBuf, results.data(), results.size() * sizeof(float)) )
  {
    std::cerr << "Unit test failed: ReadbackBuffer after compute dispatch failed." << std::endl;
    return false;
  }

  for ( uint32_t i = 0; i < kCount; ++i )
  {
    const float expected = static_cast<float>(i) * 3.0f + 1.0f;
    if ( std::abs(results[i] - expected) > 1e-5f )
    {
      std::cerr << "Unit test failed: GPU compute mismatch at " << i
                << " (got " << results[i] << ", expected " << expected << ")" << std::endl;
      return false;
    }
  }

  device.DestroyPipeline(pipeline);
  device.DestroyBuffer(outBuf);
  device.Shutdown();
  return true;
}

// ----------------------------------------------------------------------------
// TestVulkanRenderGraphBarriers
// ----------------------------------------------------------------------------

bool TestVulkanRenderGraphBarriers()
{
  Gpu::Device device;
  Gpu::DeviceCreateInfo ci;
  ci._AppName = "RTRT_RenderGraphUnitTest";
  ci._Headless = true;
  if ( !device.Initialize(ci) )
    return false;

  Gpu::RenderGraph graph;

  Gpu::TextureDesc rtDesc;
  rtDesc._Width = 64;
  rtDesc._Height = 64;
  rtDesc._Format = Gpu::Format::RGBA16Float;
  rtDesc._Usage = Gpu::TextureUsage::ColorAttachment | Gpu::TextureUsage::Sampled;

  Gpu::TextureHandle hdrTarget = graph.CreateTransientTexture(device, "HDRColor", rtDesc);
  if ( !hdrTarget.IsValid() )
    return false;

  // Verify transient reuse returns the same handle when dimensions/format match
  Gpu::TextureHandle hdrTargetReused = graph.CreateTransientTexture(device, "HDRColor", rtDesc);
  if ( hdrTargetReused != hdrTarget )
  {
    std::cerr << "Unit test failed: transient texture was not reused for identical desc." << std::endl;
    return false;
  }

  graph.AddGraphicsPass(
    "ClearPass",
    { Gpu::PassResourceAccess::WriteTexture(hdrTarget, Gpu::ResourceState::ColorAttachment) },
    [&]( Gpu::CommandList & ioCmd ) {
      Gpu::RenderPassColorAttachment att;
      att._Texture = hdrTarget;
      att._LoadOp = Gpu::LoadOp::Clear;
      att._StoreOp = Gpu::StoreOp::Store;
      att._ClearColor[0] = 0.25f;
      att._ClearColor[1] = 0.5f;
      att._ClearColor[2] = 0.75f;
      att._ClearColor[3] = 1.0f;
      ioCmd.BeginRendering(64, 64, { att });
      ioCmd.EndRendering();
    });

  graph.AddComputePass(
    "SamplePass",
    { Gpu::PassResourceAccess::ReadTexture(hdrTarget, Gpu::ResourceState::ShaderRead) },
    []( Gpu::CommandList & ) {});

  graph.Compile();
  if ( graph.GetPlannedBarrierCount() < 2u )
  {
    std::cerr << "Unit test failed: expected at least 2 planned barriers, got " << graph.GetPlannedBarrierCount() << std::endl;
    return false;
  }

  const bool execOk = device.ExecuteImmediate([&]( Gpu::CommandList & ioCmd ) {
    graph.Execute(device, ioCmd, true);
  });
  if ( !execOk )
    return false;

  graph.CollectTimestamps(device);
  if ( graph.GetLastPassTimings().size() != 2u )
    return false;

  graph.DestroyTransientResources(device);
  device.Shutdown();
  return true;
}

} // namespace Tests
} // namespace RTRT
