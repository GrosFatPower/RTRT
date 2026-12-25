#ifndef _RTRT_Gpu_RenderGraph_
#define _RTRT_Gpu_RenderGraph_

#include "RTRT/Gpu/CommandList.h"
#include "RTRT/Gpu/GpuTypes.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace RTRT
{
namespace Gpu
{

class Device;

// ----------------------------------------------------------------------------
// RenderGraph (Explicit Pass Builder + Automatic Barriers + GPU Timestamps)
// ----------------------------------------------------------------------------

enum class PassType : uint8_t
{
  Graphics = 0,
  Compute,
  Transfer
};

struct PassResourceAccess
{
  TextureHandle _Texture;
  BufferHandle  _Buffer;
  ResourceState _State   = ResourceState::General;
  bool          _IsWrite = false;

  static PassResourceAccess ReadTexture( TextureHandle iTex, ResourceState iState = ResourceState::ShaderRead )
  {
    PassResourceAccess a;
    a._Texture = iTex;
    a._State = iState;
    a._IsWrite = false;
    return a;
  }

  static PassResourceAccess WriteTexture( TextureHandle iTex, ResourceState iState = ResourceState::StorageReadWrite )
  {
    PassResourceAccess a;
    a._Texture = iTex;
    a._State = iState;
    a._IsWrite = true;
    return a;
  }

  static PassResourceAccess ReadBuffer( BufferHandle iBuf, ResourceState iState = ResourceState::ShaderRead )
  {
    PassResourceAccess a;
    a._Buffer = iBuf;
    a._State = iState;
    a._IsWrite = false;
    return a;
  }

  static PassResourceAccess WriteBuffer( BufferHandle iBuf, ResourceState iState = ResourceState::StorageReadWrite )
  {
    PassResourceAccess a;
    a._Buffer = iBuf;
    a._State = iState;
    a._IsWrite = true;
    return a;
  }
};

struct PassTiming
{
  std::string _Name;
  double      _GpuMilliseconds = 0.0;
};

class RenderGraph
{
public:

  RenderGraph() = default;
  ~RenderGraph() = default;

  void Reset();
  void DestroyTransientResources( Device & iDevice );

  void ImportTexture( const std::string & iName, TextureHandle iHandle, ResourceState iInitialState );
  void ImportBuffer( const std::string & iName, BufferHandle iHandle, ResourceState iInitialState );

  TextureHandle CreateTransientTexture( Device & iDevice, const std::string & iName, const TextureDesc & iDesc );

  void AddGraphicsPass(
    const std::string &                      iName,
    std::vector<PassResourceAccess>          iAccesses,
    std::function<void(CommandList &)>       iExecute );

  void AddComputePass(
    const std::string &                      iName,
    std::vector<PassResourceAccess>          iAccesses,
    std::function<void(CommandList &)>       iExecute );

  void AddTransferPass(
    const std::string &                      iName,
    std::vector<PassResourceAccess>          iAccesses,
    std::function<void(CommandList &)>       iExecute );

  void Compile();
  void Execute( Device & iDevice, CommandList & ioCmd, bool iEnableTimestamps = true );
  void CollectTimestamps( Device & iDevice );

  uint32_t                        GetPassCount() const { return static_cast<uint32_t>(_Passes.size()); }
  uint32_t                        GetPlannedBarrierCount() const { return _PlannedBarrierCount; }
  const std::vector<PassTiming> & GetLastPassTimings() const { return _LastTimings; }

private:

  struct PlannedBarrier
  {
    TextureHandle _Texture;
    BufferHandle  _Buffer;
    ResourceState _Before = ResourceState::Undefined;
    ResourceState _After  = ResourceState::General;
  };

  struct PassNode
  {
    std::string                        _Name;
    PassType                           _Type = PassType::Compute;
    std::vector<PassResourceAccess>    _Accesses;
    std::vector<PlannedBarrier>        _PreBarriers;
    std::function<void(CommandList &)> _Execute;
  };

  struct TransientTextureEntry
  {
    TextureHandle _Handle;
    TextureDesc   _Desc;
  };

  void AddPass(
    PassType                           iType,
    const std::string &                iName,
    std::vector<PassResourceAccess>    iAccesses,
    std::function<void(CommandList &)> iExecute );

  std::unordered_map<uint64_t, ResourceState>        _InitialTextureStates;
  std::unordered_map<uint64_t, ResourceState>        _InitialBufferStates;
  std::unordered_map<std::string, TransientTextureEntry> _TransientTextures;
  std::vector<PassNode>                              _Passes;
  std::vector<PassTiming>                            _LastTimings;
  uint32_t                                           _PlannedBarrierCount = 0;
  uint32_t                                           _LastTimestampPassCount = 0;
  bool                                               _Compiled = false;
};

} // namespace Gpu
} // namespace RTRT

#endif // _RTRT_Gpu_RenderGraph_
