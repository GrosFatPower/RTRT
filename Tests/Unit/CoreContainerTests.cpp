#include "Unit/CoreContainerTests.h"

#include <RTRT/Core/Handle.h>
#include <RTRT/Core/SparseSet.h>

#include <iostream>
#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>

namespace RTRT::Tests
{

using namespace RTRT::Core;

// ----------------------------------------------------------------------------
// TestCoreHandle
// ----------------------------------------------------------------------------
bool TestCoreHandle()
{
  static_assert(sizeof(EntityHandle) == 8, "Handle must be 64 bits");
  static_assert(!std::is_same_v<EntityHandle, MeshHandle>, "Distinct tags must produce distinct types");

  const EntityHandle invalid = EntityHandle::Invalid();
  if ( invalid.IsValid() || static_cast<bool>(invalid) )
  {
    std::cerr << "Unit test failed: invalid handle reported as valid." << std::endl;
    return false;
  }

  const EntityHandle h1{ 42u, 7u };
  if ( !h1.IsValid() || !static_cast<bool>(h1) )
  {
    std::cerr << "Unit test failed: valid handle reported as invalid." << std::endl;
    return false;
  }

  const uint64_t packed = h1.ToU64();
  const EntityHandle unpacked = EntityHandle::FromU64(packed);
  if ( unpacked != h1 )
  {
    std::cerr << "Unit test failed: Handle ToU64/FromU64 round-trip mismatch." << std::endl;
    return false;
  }

  const EntityHandle h2{ 42u, 8u };
  if ( ( h1 == h2 ) || !( h1 < h2 ) )
  {
    std::cerr << "Unit test failed: Handle comparison operators failed." << std::endl;
    return false;
  }

  std::unordered_map<EntityHandle, std::string> lookup;
  lookup[h1] = "alpha";
  lookup[h2] = "beta";
  if ( ( lookup[h1] != "alpha" ) || ( lookup[h2] != "beta" ) )
  {
    std::cerr << "Unit test failed: std::hash<Handle> map lookup failed." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestCoreHandleAllocator
// ----------------------------------------------------------------------------
bool TestCoreHandleAllocator()
{
  HandleAllocator<EntityTag> allocator;
  allocator.Reserve(8u);

  const EntityHandle a = allocator.Allocate();
  const EntityHandle b = allocator.Allocate();
  const EntityHandle c = allocator.Allocate();

  if ( !a.IsValid() || !b.IsValid() || !c.IsValid() )
  {
    std::cerr << "Unit test failed: allocator returned invalid handle." << std::endl;
    return false;
  }
  if ( ( allocator.AliveCount() != 3u ) || !allocator.IsAlive(a) || !allocator.IsAlive(b) || !allocator.IsAlive(c) )
  {
    std::cerr << "Unit test failed: allocator alive tracking mismatch." << std::endl;
    return false;
  }

  if ( !allocator.Release(b) )
  {
    std::cerr << "Unit test failed: releasing live handle failed." << std::endl;
    return false;
  }
  if ( allocator.Release(b) )
  {
    std::cerr << "Unit test failed: double-release succeeded." << std::endl;
    return false;
  }
  if ( allocator.IsAlive(b) || ( allocator.AliveCount() != 2u ) )
  {
    std::cerr << "Unit test failed: released handle still alive." << std::endl;
    return false;
  }

  // Reallocate should reuse b's slot with an incremented generation.
  const EntityHandle bReused = allocator.Allocate();
  if ( ( bReused._Index != b._Index ) || ( bReused._Generation == b._Generation ) || !bReused.IsValid() )
  {
    std::cerr << "Unit test failed: slot reuse did not increment generation." << std::endl;
    return false;
  }
  if ( allocator.IsAlive(b) || !allocator.IsAlive(bReused) )
  {
    std::cerr << "Unit test failed: stale handle check failed after reuse." << std::endl;
    return false;
  }

  allocator.Clear();
  if ( ( allocator.AliveCount() != 0u ) || allocator.IsAlive(a) || allocator.IsAlive(bReused) )
  {
    std::cerr << "Unit test failed: allocator Clear did not reset state." << std::endl;
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// TestCoreSparseSet
// ----------------------------------------------------------------------------
bool TestCoreSparseSet()
{
  HandleAllocator<EntityTag> allocator;
  SparseSet<int, EntityTag> values;

  const EntityHandle e0 = allocator.Allocate();
  const EntityHandle e1 = allocator.Allocate();
  const EntityHandle e2 = allocator.Allocate();

  values.Emplace(e0, 100);
  values.Insert(e1, 200);
  values.Emplace(e2, 300);

  if ( ( values.Size() != 3u ) || !values.Has(e0) || !values.Has(e1) || !values.Has(e2) )
  {
    std::cerr << "Unit test failed: SparseSet Emplace/Has failed." << std::endl;
    return false;
  }
  if ( ( values.Get(e0) != 100 ) || ( values.Get(e1) != 200 ) || ( values.Get(e2) != 300 ) )
  {
    std::cerr << "Unit test failed: SparseSet Get values mismatch." << std::endl;
    return false;
  }

  // Overwrite existing entry in-place.
  values.Emplace(e1, 250);
  if ( ( values.Size() != 3u ) || ( values.Get(e1) != 250 ) )
  {
    std::cerr << "Unit test failed: SparseSet in-place overwrite failed." << std::endl;
    return false;
  }

  // Stale generation handle must be rejected even when index is occupied.
  const EntityHandle staleE1{ e1._Index, e1._Generation + 1u };
  if ( values.Has(staleE1) || ( values.TryGet(staleE1) != nullptr ) || values.Remove(staleE1) )
  {
    std::cerr << "Unit test failed: SparseSet accepted stale generation handle." << std::endl;
    return false;
  }

  // Remove middle element (triggers swap-and-pop of e2 into e1's dense slot).
  if ( !values.Remove(e1) || values.Has(e1) || ( values.Size() != 2u ) )
  {
    std::cerr << "Unit test failed: SparseSet Remove middle element failed." << std::endl;
    return false;
  }
  if ( !values.Has(e0) || !values.Has(e2) || ( values.Get(e0) != 100 ) || ( values.Get(e2) != 300 ) )
  {
    std::cerr << "Unit test failed: SparseSet swap-and-pop corrupted remaining elements." << std::endl;
    return false;
  }

  // Dense data and handle arrays must remain aligned.
  if ( values.Data().size() != values.Handles().size() )
  {
    std::cerr << "Unit test failed: SparseSet dense data/handle size mismatch." << std::endl;
    return false;
  }
  for ( size_t i = 0; i < values.Handles().size(); ++i )
  {
    if ( values.Get(values.Handles()[i]) != values.Data()[i] )
    {
      std::cerr << "Unit test failed: SparseSet dense iteration alignment mismatch." << std::endl;
      return false;
    }
  }

  // Verify move-only payload support.
  SparseSet<std::unique_ptr<int>, MeshTag> moveOnly;
  HandleAllocator<MeshTag> meshAlloc;
  const MeshHandle m0 = meshAlloc.Allocate();
  const MeshHandle m1 = meshAlloc.Allocate();
  moveOnly.Emplace(m0, std::make_unique<int>(7));
  moveOnly.Emplace(m1, std::make_unique<int>(9));
  moveOnly.Remove(m0);
  if ( ( moveOnly.Size() != 1u ) || !moveOnly.Has(m1) || ( *moveOnly.Get(m1) != 9 ) )
  {
    std::cerr << "Unit test failed: SparseSet move-only type swap-and-pop failed." << std::endl;
    return false;
  }

  values.Clear();
  if ( !values.Empty() || values.Has(e0) || values.Has(e2) )
  {
    std::cerr << "Unit test failed: SparseSet Clear failed." << std::endl;
    return false;
  }

  return true;
}

} // namespace RTRT::Tests
