#include "RTRT/Gpu/RenderGraph.h"
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
#include "Gpu/Vulkan/VulkanInternal.h"
#endif

namespace RTRT
{
namespace Gpu
{

// ----------------------------------------------------------------------------
// RenderGraph Lifecycle
// ----------------------------------------------------------------------------

void RenderGraph::Reset()
{
  _InitialTextureStates.clear();
  _InitialBufferStates.clear();
  _Passes.clear();
  _PlannedBarrierCount = 0;
  _Compiled = false;
}

void RenderGraph::DestroyTransientResources( Device & iDevice )
{
  for ( auto & kv : _TransientTextures )
  {
    if ( kv.second._Handle.IsValid() )
      iDevice.DestroyTexture(kv.second._Handle);
  }
  _TransientTextures.clear();
}

void RenderGraph::ImportTexture( const std::string & iName, TextureHandle iHandle, ResourceState iInitialState )
{
  (void)iName;
  if ( iHandle.IsValid() )
    _InitialTextureStates[iHandle.ToU64()] = iInitialState;
}

void RenderGraph::ImportBuffer( const std::string & iName, BufferHandle iHandle, ResourceState iInitialState )
{
  (void)iName;
  if ( iHandle.IsValid() )
    _InitialBufferStates[iHandle.ToU64()] = iInitialState;
}

TextureHandle RenderGraph::CreateTransientTexture( Device & iDevice, const std::string & iName, const TextureDesc & iDesc )
{
  auto it = _TransientTextures.find(iName);
  if ( it != _TransientTextures.end() )
  {
    const TextureDesc & existing = it->second._Desc;
    const bool same = ( existing._Width == iDesc._Width )
      && ( existing._Height == iDesc._Height )
      && ( existing._Depth == iDesc._Depth )
      && ( existing._Format == iDesc._Format )
      && ( existing._Usage == iDesc._Usage );
    if ( same && it->second._Handle.IsValid() )
    {
      _InitialTextureStates[it->second._Handle.ToU64()] = ResourceState::Undefined;
      return it->second._Handle;
    }

    if ( it->second._Handle.IsValid() )
    {
      iDevice.WaitIdle();
      iDevice.DestroyTexture(it->second._Handle);
    }
  }

  TextureHandle handle = iDevice.CreateTexture(iDesc);
  _TransientTextures[iName] = { handle, iDesc };
  if ( handle.IsValid() )
    _InitialTextureStates[handle.ToU64()] = ResourceState::Undefined;
  return handle;
}

// ----------------------------------------------------------------------------
// Pass Registration
// ----------------------------------------------------------------------------

void RenderGraph::AddGraphicsPass(
  const std::string &                iName,
  std::vector<PassResourceAccess>    iAccesses,
  std::function<void(CommandList &)> iExecute )
{
  AddPass(PassType::Graphics, iName, std::move(iAccesses), std::move(iExecute));
}

void RenderGraph::AddComputePass(
  const std::string &                iName,
  std::vector<PassResourceAccess>    iAccesses,
  std::function<void(CommandList &)> iExecute )
{
  AddPass(PassType::Compute, iName, std::move(iAccesses), std::move(iExecute));
}

void RenderGraph::AddTransferPass(
  const std::string &                iName,
  std::vector<PassResourceAccess>    iAccesses,
  std::function<void(CommandList &)> iExecute )
{
  AddPass(PassType::Transfer, iName, std::move(iAccesses), std::move(iExecute));
}

void RenderGraph::AddPass(
  PassType                           iType,
  const std::string &                iName,
  std::vector<PassResourceAccess>    iAccesses,
  std::function<void(CommandList &)> iExecute )
{
  PassNode node;
  node._Name = iName;
  node._Type = iType;
  node._Accesses = std::move(iAccesses);
  node._Execute = std::move(iExecute);
  _Passes.push_back(std::move(node));
  _Compiled = false;
}

// ----------------------------------------------------------------------------
// Compilation (State Tracking & Automatic Barrier Insertion)
// ----------------------------------------------------------------------------

void RenderGraph::Compile()
{
  std::unordered_map<uint64_t, ResourceState> texStates = _InitialTextureStates;
  std::unordered_map<uint64_t, bool>          texDirtyWrite;
  std::unordered_map<uint64_t, ResourceState> bufStates = _InitialBufferStates;
  std::unordered_map<uint64_t, bool>          bufDirtyWrite;

  _PlannedBarrierCount = 0;

  for ( PassNode & pass : _Passes )
  {
    pass._PreBarriers.clear();

    for ( const PassResourceAccess & access : pass._Accesses )
    {
      if ( access._Texture.IsValid() )
      {
        const uint64_t key = access._Texture.ToU64();
        const ResourceState cur = texStates.count(key) ? texStates[key] : ResourceState::Undefined;
        const bool hadWrite = texDirtyWrite.count(key) ? texDirtyWrite[key] : false;

        if ( ( cur != access._State ) || hadWrite )
        {
          PlannedBarrier b;
          b._Texture = access._Texture;
          b._Before = cur;
          b._After = access._State;
          pass._PreBarriers.push_back(b);
          ++_PlannedBarrierCount;
        }

        texStates[key] = access._State;
        texDirtyWrite[key] = access._IsWrite;
      }

      if ( access._Buffer.IsValid() )
      {
        const uint64_t key = access._Buffer.ToU64();
        const ResourceState cur = bufStates.count(key) ? bufStates[key] : ResourceState::Undefined;
        const bool hadWrite = bufDirtyWrite.count(key) ? bufDirtyWrite[key] : false;

        if ( ( cur != access._State ) || hadWrite )
        {
          PlannedBarrier b;
          b._Buffer = access._Buffer;
          b._Before = cur;
          b._After = access._State;
          pass._PreBarriers.push_back(b);
          ++_PlannedBarrierCount;
        }

        bufStates[key] = access._State;
        bufDirtyWrite[key] = access._IsWrite;
      }
    }
  }

  _Compiled = true;
}

// ----------------------------------------------------------------------------
// Execution & GPU Timestamps
// ----------------------------------------------------------------------------

void RenderGraph::Execute( Device & iDevice, CommandList & ioCmd, bool iEnableTimestamps )
{
  (void)iDevice;
  if ( !_Compiled )
    Compile();

  const uint32_t passCount = static_cast<uint32_t>(_Passes.size());
  const bool recordTimestamps = iEnableTimestamps && ( passCount > 0 ) && ( passCount * 2u <= 256u );

  if ( recordTimestamps )
    ioCmd.ResetTimestampQueries(0u, passCount * 2u);

  _LastTimings.resize(passCount);
  _LastTimestampPassCount = recordTimestamps ? passCount : 0u;

  for ( uint32_t i = 0; i < passCount; ++i )
  {
    PassNode & pass = _Passes[i];
    _LastTimings[i]._Name = pass._Name;
    _LastTimings[i]._GpuMilliseconds = 0.0;

    for ( const PlannedBarrier & b : pass._PreBarriers )
    {
      if ( b._Texture.IsValid() )
        ioCmd.Barrier(b._Texture, b._Before, b._After);
      else if ( b._Buffer.IsValid() )
        ioCmd.Barrier(b._Buffer, b._Before, b._After);
    }

    if ( recordTimestamps )
      ioCmd.WriteTimestamp(i * 2u, false);

    if ( pass._Execute )
      pass._Execute(ioCmd);

    if ( recordTimestamps )
      ioCmd.WriteTimestamp(i * 2u + 1u, true);
  }
}

void RenderGraph::CollectTimestamps( Device & iDevice )
{
#if defined(RTRT_HAS_VULKAN) && RTRT_HAS_VULKAN
  if ( !iDevice.IsInitialized() || ( _LastTimestampPassCount == 0 ) )
    return;

  std::vector<uint64_t> ticks;
  if ( !iDevice.GetImpl()->ReadTimestampQueryResults(0u, _LastTimestampPassCount * 2u, ticks) )
    return;

  const double nsPerTick = static_cast<double>(iDevice.GetFeatures()._TimestampPeriodNs);
  for ( uint32_t i = 0; i < _LastTimestampPassCount; ++i )
  {
    const uint64_t start = ticks[i * 2u];
    const uint64_t end   = ticks[i * 2u + 1u];
    if ( ( i < _LastTimings.size() ) && ( end >= start ) )
      _LastTimings[i]._GpuMilliseconds = static_cast<double>(end - start) * nsPerTick * 1e-6;
  }
#else
  (void)iDevice;
#endif
}

} // namespace Gpu
} // namespace RTRT
