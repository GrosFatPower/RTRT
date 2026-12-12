#ifndef _RTRT_Core_SparseSet_
#define _RTRT_Core_SparseSet_

#include <RTRT/Core/Handle.h>

#include <cassert>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace RTRT::Core
{

// ----------------------------------------------------------------------------
// SparseSet<T, Tag>
// Cache-friendly dense storage keyed by generational Handle<Tag>.
// ----------------------------------------------------------------------------
template <typename T, typename Tag = EntityTag>
class SparseSet
{
public:
  using HandleType = Handle<Tag>;
  static constexpr uint32_t kInvalidDenseIndex = std::numeric_limits<uint32_t>::max();

  template <typename... Args>
  T & Emplace( HandleType iHandle, Args &&... iArgs )
  {
    assert(iHandle.IsValid());

    const uint32_t index = iHandle._Index;
    if ( index >= _Sparse.size() )
      _Sparse.resize(static_cast<size_t>(index) + 1u, kInvalidDenseIndex);

    const uint32_t existingDense = _Sparse[index];
    if ( existingDense != kInvalidDenseIndex )
    {
      _DenseHandles[existingDense] = iHandle;
      _DenseData[existingDense]    = T(std::forward<Args>(iArgs)...);
      return _DenseData[existingDense];
    }

    const uint32_t denseIndex = static_cast<uint32_t>(_DenseData.size());
    _Sparse[index] = denseIndex;
    _DenseHandles.push_back(iHandle);
    _DenseData.emplace_back(std::forward<Args>(iArgs)...);
    return _DenseData.back();
  }

  T & Insert( HandleType iHandle, const T & iValue )
  {
    return Emplace(iHandle, iValue);
  }

  T & Insert( HandleType iHandle, T && iValue )
  {
    return Emplace(iHandle, std::move(iValue));
  }

  bool Remove( HandleType iHandle )
  {
    if ( !Has(iHandle) )
      return false;

    const uint32_t denseIndex     = _Sparse[iHandle._Index];
    const uint32_t lastDenseIndex = static_cast<uint32_t>(_DenseData.size() - 1u);

    if ( denseIndex != lastDenseIndex )
    {
      const HandleType movedHandle = _DenseHandles[lastDenseIndex];
      _DenseHandles[denseIndex]    = movedHandle;
      _DenseData[denseIndex]       = std::move(_DenseData[lastDenseIndex]);
      _Sparse[movedHandle._Index]  = denseIndex;
    }

    _DenseHandles.pop_back();
    _DenseData.pop_back();
    _Sparse[iHandle._Index] = kInvalidDenseIndex;
    return true;
  }

  bool Has( HandleType iHandle ) const noexcept
  {
    if ( !iHandle.IsValid() )
      return false;
    if ( iHandle._Index >= _Sparse.size() )
      return false;

    const uint32_t denseIndex = _Sparse[iHandle._Index];
    if ( denseIndex == kInvalidDenseIndex )
      return false;

    return ( _DenseHandles[denseIndex]._Generation == iHandle._Generation );
  }

  T * TryGet( HandleType iHandle ) noexcept
  {
    if ( !Has(iHandle) )
      return nullptr;
    return &_DenseData[_Sparse[iHandle._Index]];
  }

  const T * TryGet( HandleType iHandle ) const noexcept
  {
    if ( !Has(iHandle) )
      return nullptr;
    return &_DenseData[_Sparse[iHandle._Index]];
  }

  T & Get( HandleType iHandle )
  {
    assert(Has(iHandle));
    return _DenseData[_Sparse[iHandle._Index]];
  }

  const T & Get( HandleType iHandle ) const
  {
    assert(Has(iHandle));
    return _DenseData[_Sparse[iHandle._Index]];
  }

  void Clear()
  {
    _Sparse.clear();
    _DenseHandles.clear();
    _DenseData.clear();
  }

  void Reserve( uint32_t iCapacity )
  {
    _DenseHandles.reserve(iCapacity);
    _DenseData.reserve(iCapacity);
  }

  uint32_t Size()  const noexcept { return static_cast<uint32_t>(_DenseData.size()); }
  bool     Empty() const noexcept { return _DenseData.empty(); }

  std::vector<T>                & Data()          noexcept { return _DenseData;    }
  const std::vector<T>          & Data()    const noexcept { return _DenseData;    }
  const std::vector<HandleType> & Handles() const noexcept { return _DenseHandles; }

  auto begin()       noexcept { return _DenseData.begin();  }
  auto end()         noexcept { return _DenseData.end();    }
  auto begin() const noexcept { return _DenseData.begin();  }
  auto end()   const noexcept { return _DenseData.end();    }

private:
  std::vector<uint32_t>   _Sparse;
  std::vector<HandleType> _DenseHandles;
  std::vector<T>          _DenseData;
};

} // namespace RTRT::Core

#endif /* _RTRT_Core_SparseSet_ */
