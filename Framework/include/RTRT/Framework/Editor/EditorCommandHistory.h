#ifndef _RTRT_Framework_EditorCommandHistory_
#define _RTRT_Framework_EditorCommandHistory_

#include <RTRT/Assets/Registry.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/World/EntityWorld.h>

#include <cstdint>
#include <string>
#include <vector>

namespace RTRT::Framework
{

// ----------------------------------------------------------------------------
// EditorCommandHistory
// GUID-keyed Undo/Redo stack and zero-disk Play-In-Editor (PIE) snapshot
// controller backed by World::Serializer in-memory JSON snapshots.
// ----------------------------------------------------------------------------
class EditorCommandHistory
{
public:
  struct SnapshotEntry
  {
    std::string _Label;
    std::string _WorldJson;
  };

  EditorCommandHistory() = default;
  ~EditorCommandHistory() = default;

  void Clear();
  void SetMaxEntries( size_t iMaxEntries ) noexcept { _MaxEntries = iMaxEntries; }

  void CaptureBaseline( const World::EntityWorld & iWorld, const Assets::Registry & iAssets );
  void RecordSnapshot( const std::string & iLabel,
                       const World::EntityWorld & iWorld,
                       const Assets::Registry & iAssets );

  bool CanUndo() const noexcept;
  bool CanRedo() const noexcept;

  bool Undo( World::EntityWorld & ioWorld,
             Assets::Registry & ioAssets,
             Core::EntityHandle * ioSelectedEntity = nullptr );

  bool Redo( World::EntityWorld & ioWorld,
             Assets::Registry & ioAssets,
             Core::EntityHandle * ioSelectedEntity = nullptr );

  size_t EntryCount() const noexcept { return _Entries.size(); }
  size_t CurrentIndex() const noexcept { return _CurrentIndex; }
  const std::string & GetLastActionLabel() const noexcept;

  // Play-In-Editor (PIE) snapshot / restore
  bool EnterPlayMode( const World::EntityWorld & iWorld, const Assets::Registry & iAssets );
  bool ExitPlayMode( World::EntityWorld & ioWorld,
                     Assets::Registry & ioAssets,
                     Core::EntityHandle * ioSelectedEntity = nullptr );
  bool IsPlaying() const noexcept { return _IsPlaying; }

  static Core::EntityHandle FindEntityByGuid( const World::EntityWorld & iWorld, uint64_t iGuid ) noexcept;

private:
  bool RestoreEntry( const std::string & iWorldJson,
                     World::EntityWorld & ioWorld,
                     Assets::Registry & ioAssets,
                     Core::EntityHandle * ioSelectedEntity );

  std::vector<SnapshotEntry> _Entries;
  size_t                     _CurrentIndex = 0u;
  size_t                     _MaxEntries   = 64u;
  bool                       _IsPlaying    = false;
  std::string                _PieSnapshotJson;
  uint64_t                   _PieSelectedGuid = 0u;
};

} // namespace RTRT::Framework

#endif /* _RTRT_Framework_EditorCommandHistory_ */
