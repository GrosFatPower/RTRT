#include <RTRT/Framework/Editor/EditorCommandHistory.h>
#include <RTRT/World/Serializer.h>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// Clear & Lookup
// ----------------------------------------------------------------------------
void EditorCommandHistory::Clear()
{
  _Entries.clear();
  _CurrentIndex    = 0u;
  _IsPlaying       = false;
  _PieSnapshotJson.clear();
  _PieSelectedGuid = 0u;
}

Core::EntityHandle EditorCommandHistory::FindEntityByGuid( const World::EntityWorld & iWorld, uint64_t iGuid ) noexcept
{
  if ( iGuid == 0u )
    return Core::EntityHandle::Invalid();

  const auto & handles = iWorld.Tags().Handles();
  const auto & tags    = iWorld.Tags().Data();
  for ( size_t i = 0u; i < handles.size(); ++i )
  {
    if ( tags[i]._Guid == iGuid )
      return handles[i];
  }
  return Core::EntityHandle::Invalid();
}

const std::string & EditorCommandHistory::GetLastActionLabel() const noexcept
{
  static const std::string sEmpty;
  if ( _Entries.empty() || ( _CurrentIndex >= _Entries.size() ) )
    return sEmpty;
  return _Entries[_CurrentIndex]._Label;
}

// ----------------------------------------------------------------------------
// Undo / Redo Stack
// ----------------------------------------------------------------------------
void EditorCommandHistory::CaptureBaseline( const World::EntityWorld & iWorld, const Assets::Registry & iAssets )
{
  std::string json;
  if ( !World::Serializer::SaveWorldToString(iWorld, iAssets, json) )
    return;

  _Entries.clear();
  _Entries.push_back(SnapshotEntry{ "Baseline", std::move(json) });
  _CurrentIndex = 0u;
}

void EditorCommandHistory::RecordSnapshot( const std::string & iLabel,
                                           const World::EntityWorld & iWorld,
                                           const Assets::Registry & iAssets )
{
  if ( _IsPlaying )
    return;

  std::string json;
  if ( !World::Serializer::SaveWorldToString(iWorld, iAssets, json) )
    return;

  // Discard redo branch on new edit.
  if ( !_Entries.empty() && ( _CurrentIndex + 1u < _Entries.size() ) )
    _Entries.resize(_CurrentIndex + 1u);

  if ( !_Entries.empty() && ( _Entries.back()._WorldJson == json ) )
    return;

  _Entries.push_back(SnapshotEntry{ iLabel, std::move(json) });

  if ( _Entries.size() > _MaxEntries )
  {
    const size_t drop = _Entries.size() - _MaxEntries;
    _Entries.erase(_Entries.begin(), _Entries.begin() + static_cast<ptrdiff_t>(drop));
  }

  _CurrentIndex = _Entries.size() - 1u;
}

bool EditorCommandHistory::CanUndo() const noexcept
{
  return !_IsPlaying && ( _Entries.size() > 1u ) && ( _CurrentIndex > 0u );
}

bool EditorCommandHistory::CanRedo() const noexcept
{
  return !_IsPlaying && ( ( _CurrentIndex + 1u ) < _Entries.size() );
}

bool EditorCommandHistory::RestoreEntry( const std::string & iWorldJson,
                                         World::EntityWorld & ioWorld,
                                         Assets::Registry & ioAssets,
                                         Core::EntityHandle * ioSelectedEntity )
{
  uint64_t selectedGuid = 0u;
  if ( ioSelectedEntity && ioSelectedEntity->IsValid() && ioWorld.IsAlive(*ioSelectedEntity) )
  {
    if ( const World::TagComponent * tag = ioWorld.GetTag(*ioSelectedEntity) )
      selectedGuid = tag->_Guid;
  }

  if ( !World::Serializer::LoadWorldFromString(iWorldJson, ioWorld, ioAssets) )
    return false;

  if ( ioSelectedEntity )
    *ioSelectedEntity = FindEntityByGuid(ioWorld, selectedGuid);

  return true;
}

bool EditorCommandHistory::Undo( World::EntityWorld & ioWorld,
                                 Assets::Registry & ioAssets,
                                 Core::EntityHandle * ioSelectedEntity )
{
  if ( !CanUndo() )
    return false;

  const size_t nextIdx = _CurrentIndex - 1u;
  if ( !RestoreEntry(_Entries[nextIdx]._WorldJson, ioWorld, ioAssets, ioSelectedEntity) )
    return false;

  _CurrentIndex = nextIdx;
  return true;
}

bool EditorCommandHistory::Redo( World::EntityWorld & ioWorld,
                                 Assets::Registry & ioAssets,
                                 Core::EntityHandle * ioSelectedEntity )
{
  if ( !CanRedo() )
    return false;

  const size_t nextIdx = _CurrentIndex + 1u;
  if ( !RestoreEntry(_Entries[nextIdx]._WorldJson, ioWorld, ioAssets, ioSelectedEntity) )
    return false;

  _CurrentIndex = nextIdx;
  return true;
}

// ----------------------------------------------------------------------------
// Play-In-Editor (PIE) Snapshot / Restore
// ----------------------------------------------------------------------------
bool EditorCommandHistory::EnterPlayMode( const World::EntityWorld & iWorld, const Assets::Registry & iAssets )
{
  if ( _IsPlaying )
    return true;

  std::string json;
  if ( !World::Serializer::SaveWorldToString(iWorld, iAssets, json) )
    return false;

  _PieSnapshotJson = std::move(json);
  _IsPlaying       = true;
  return true;
}

bool EditorCommandHistory::ExitPlayMode( World::EntityWorld & ioWorld,
                                         Assets::Registry & ioAssets,
                                         Core::EntityHandle * ioSelectedEntity )
{
  if ( !_IsPlaying )
    return false;

  const bool ok = RestoreEntry(_PieSnapshotJson, ioWorld, ioAssets, ioSelectedEntity);
  _PieSnapshotJson.clear();
  _IsPlaying = false;
  return ok;
}

} // namespace RTRT::Framework
