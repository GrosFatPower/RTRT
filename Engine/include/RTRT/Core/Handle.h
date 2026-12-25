#ifndef _RTRT_Core_Handle_
#define _RTRT_Core_Handle_

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace RTRT::Core
{

// ----------------------------------------------------------------------------
// Handle<Tag>
// ----------------------------------------------------------------------------
template <typename Tag>
struct Handle
{
  uint32_t _Index      = 0u;
  uint32_t _Generation = 0u;

  constexpr bool IsValid() const noexcept { return ( _Generation != 0u ); }
  constexpr explicit operator bool() const noexcept { return IsValid(); }

  constexpr uint64_t ToU64() const noexcept
  {
    return ( static_cast<uint64_t>(_Generation) << 32 ) | static_cast<uint64_t>(_Index);
  }

  static constexpr Handle FromU64( uint64_t iPacked ) noexcept
  {
    return Handle{
      static_cast<uint32_t>(iPacked & 0xFFFFFFFFu),
      static_cast<uint32_t>(iPacked >> 32)
    };
  }

  static constexpr Handle Invalid() noexcept { return Handle{}; }

  constexpr bool operator==( const Handle & iOther ) const noexcept = default;
  constexpr auto operator<=>( const Handle & iOther ) const noexcept = default;
};

// ----------------------------------------------------------------------------
// Standard Engine Handle Tags & Aliases
// ----------------------------------------------------------------------------
struct EntityTag     {};
struct MeshTag       {};
struct MaterialTag   {};
struct TextureTag    {};
struct SkeletonTag   {};
struct AnimClipTag   {};
struct EnvMapTag     {};

using EntityHandle   = Handle<EntityTag>;
using MeshHandle     = Handle<MeshTag>;
using MaterialHandle = Handle<MaterialTag>;
using TextureHandle  = Handle<TextureTag>;
using SkeletonHandle = Handle<SkeletonTag>;
using AnimClipHandle = Handle<AnimClipTag>;
using EnvMapHandle   = Handle<EnvMapTag>;

// ----------------------------------------------------------------------------
// HandleAllocator<Tag>
// ----------------------------------------------------------------------------
template <typename Tag>
class HandleAllocator
{
public:
  using HandleType = Handle<Tag>;

  HandleType Allocate()
  {
    uint32_t index = 0u;
    if ( !_FreeList.empty() )
    {
      index = _FreeList.back();
      _FreeList.pop_back();
    }
    else
    {
      index = static_cast<uint32_t>(_Generations.size());
      _Generations.push_back(1u);
      _Alive.push_back(0u);
    }

    _Alive[index] = 1u;
    ++_AliveCount;
    return HandleType{ index, _Generations[index] };
  }

  bool Release( HandleType iHandle )
  {
    if ( !IsAlive(iHandle) )
      return false;

    const uint32_t index = iHandle._Index;
    _Alive[index] = 0u;
    --_AliveCount;

    // Increment generation, skipping 0 (reserved for invalid handles).
    uint32_t nextGen = _Generations[index] + 1u;
    if ( 0u == nextGen )
      nextGen = 1u;
    _Generations[index] = nextGen;

    _FreeList.push_back(index);
    return true;
  }

  bool IsAlive( HandleType iHandle ) const noexcept
  {
    if ( !iHandle.IsValid() )
      return false;
    if ( iHandle._Index >= _Generations.size() )
      return false;
    return ( _Alive[iHandle._Index] != 0u ) && ( _Generations[iHandle._Index] == iHandle._Generation );
  }

  void Clear()
  {
    _Generations.clear();
    _Alive.clear();
    _FreeList.clear();
    _AliveCount = 0u;
  }

  void Reserve( uint32_t iCapacity )
  {
    _Generations.reserve(iCapacity);
    _Alive.reserve(iCapacity);
    _FreeList.reserve(iCapacity);
  }

  uint32_t AliveCount() const noexcept { return _AliveCount; }
  uint32_t Capacity()   const noexcept { return static_cast<uint32_t>(_Generations.size()); }

private:
  std::vector<uint32_t> _Generations;
  std::vector<uint8_t>  _Alive;
  std::vector<uint32_t> _FreeList;
  uint32_t              _AliveCount = 0u;
};

} // namespace RTRT::Core

namespace std
{

template <typename Tag>
struct hash<RTRT::Core::Handle<Tag>>
{
  size_t operator()( const RTRT::Core::Handle<Tag> & iHandle ) const noexcept
  {
    return std::hash<uint64_t>{}(iHandle.ToU64());
  }
};

} // namespace std

#endif /* _RTRT_Core_Handle_ */
