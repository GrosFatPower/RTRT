#include <RTRT/Framework/Editor/DebugTelemetryUI.h>

#include "imgui.h"

#include <algorithm>
#include <vector>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// RecordFrame & Percentiles
// ----------------------------------------------------------------------------
void DebugTelemetryUI::RecordFrame( float iCpuFrameMs, const std::vector<Gpu::PassTiming> & iPassTimings )
{
  _FrameTimesMs[_WriteIdx] = std::max(0.0f, iCpuFrameMs);
  _WriteIdx = ( _WriteIdx + 1u ) % kHistoryCapacity;
  if ( _SampleCount < kHistoryCapacity )
    ++_SampleCount;

  _LastPassTimings = iPassTimings;
  RecomputePercentiles();
}

void DebugTelemetryUI::RecomputePercentiles()
{
  if ( _SampleCount == 0u )
  {
    _P50Ms = _P95Ms = _P99Ms = 0.0f;
    return;
  }

  std::vector<float> sorted(_FrameTimesMs.begin(), _FrameTimesMs.begin() + static_cast<ptrdiff_t>(_SampleCount));
  std::sort(sorted.begin(), sorted.end());

  auto pickPct = [&]( float iP ) -> float
  {
    const size_t idx = std::min(sorted.size() - 1u, static_cast<size_t>(iP * static_cast<float>(sorted.size() - 1u)));
    return sorted[idx];
  };

  _P50Ms = pickPct(0.50f);
  _P95Ms = pickPct(0.95f);
  _P99Ms = pickPct(0.99f);
}

// ----------------------------------------------------------------------------
// Draw
// ----------------------------------------------------------------------------
void DebugTelemetryUI::Draw( bool & ioOpen )
{
  if ( !ioOpen )
    return;

  if ( ImGui::Begin("Debug Telemetry (F3)", &ioOpen) )
  {
    ImGui::Text("Rolling %zu frames | p50: %.2f ms | p95: %.2f ms | p99: %.2f ms",
                _SampleCount, _P50Ms, _P95Ms, _P99Ms);

    ImGui::Separator();
    ImGui::Text("Instances: %u visible / %u culled", _Counters._VisibleInstances, _Counters._CulledInstances);
    ImGui::Text("LODs: L0=%u L1=%u L2=%u L3=%u",
                _Counters._LodCounts[0], _Counters._LodCounts[1], _Counters._LodCounts[2], _Counters._LodCounts[3]);
    ImGui::Text("Particles: %u | Decals: %u | Audio Voices: %u (stolen: %u)",
                _Counters._ActiveParticles, _Counters._ActiveDecals, _Counters._ActiveVoices, _Counters._StolenVoices);

    ImGui::Separator();
    ImGui::TextUnformatted("3D Debug Draw Toggles:");
    ImGui::Checkbox("Physics Colliders", &_Toggles._ShowPhysicsColliders);
    ImGui::Checkbox("FlowField Vectors", &_Toggles._ShowFlowField);
    ImGui::Checkbox("Skeleton Sockets", &_Toggles._ShowSkeletonSockets);

    if ( !_LastPassTimings.empty() )
    {
      ImGui::Separator();
      ImGui::TextUnformatted("GPU Pass Timings (ms):");
      for ( const Gpu::PassTiming & pt : _LastPassTimings )
        ImGui::Text("  %-28s %.3f ms", pt._Name.c_str(), pt._GpuMilliseconds);
    }
  }
  ImGui::End();
}

} // namespace RTRT::Framework
