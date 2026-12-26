#ifndef _RTRT_Framework_DebugTelemetryUI_
#define _RTRT_Framework_DebugTelemetryUI_

#include <RTRT/Gpu/RenderGraph.h>

#include <array>
#include <cstdint>
#include <vector>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// TelemetryCounters & DebugDrawToggles
// ----------------------------------------------------------------------------
struct TelemetryCounters
{
  uint32_t _VisibleInstances = 0u;
  uint32_t _CulledInstances  = 0u;
  uint32_t _LodCounts[4]     = {};
  uint32_t _ActiveParticles  = 0u;
  uint32_t _ActiveDecals     = 0u;
  uint32_t _ActiveVoices     = 0u;
  uint32_t _StolenVoices     = 0u;
};

struct DebugDrawToggles
{
  bool _ShowPhysicsColliders = false;
  bool _ShowFlowField        = false;
  bool _ShowSkeletonSockets  = false;
};

// ----------------------------------------------------------------------------
// DebugTelemetryUI (F3 Overlay)
// Rolling 1,000-frame p50/p95/p99 frame profiler, GPU pass timings,
// cull/LOD/particle/decal/voice counters, and 3D debug draw toggles.
// ----------------------------------------------------------------------------
class DebugTelemetryUI
{
public:
  static constexpr size_t kHistoryCapacity = 1000u;

  DebugTelemetryUI() = default;
  ~DebugTelemetryUI() = default;

  void RecordFrame( float iCpuFrameMs, const std::vector<Gpu::PassTiming> & iPassTimings );
  void SetCounters( const TelemetryCounters & iCounters ) noexcept { _Counters = iCounters; }

  void Draw( bool & ioOpen );

  float GetP50Ms() const noexcept { return _P50Ms; }
  float GetP95Ms() const noexcept { return _P95Ms; }
  float GetP99Ms() const noexcept { return _P99Ms; }

  DebugDrawToggles & Toggles() noexcept { return _Toggles; }
  const DebugDrawToggles & Toggles() const noexcept { return _Toggles; }

private:
  void RecomputePercentiles();

  std::array<float, kHistoryCapacity> _FrameTimesMs = {};
  size_t                              _WriteIdx     = 0u;
  size_t                              _SampleCount  = 0u;

  float                               _P50Ms        = 0.0f;
  float                               _P95Ms        = 0.0f;
  float                               _P99Ms        = 0.0f;
  std::vector<Gpu::PassTiming>        _LastPassTimings;
  TelemetryCounters                   _Counters;
  DebugDrawToggles                    _Toggles;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_DebugTelemetryUI_ */
