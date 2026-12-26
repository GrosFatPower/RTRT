#ifndef _RTRT_Assets_Registry_
#define _RTRT_Assets_Registry_

#include <RTRT/Assets/AssetTypes.h>
#include <RTRT/Core/Handle.h>
#include <RTRT/Core/SparseSet.h>

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace RTRT::Assets
{

// ----------------------------------------------------------------------------
// AssetPool<AssetT, Tag>
// Slot-map storage with optional name/path deduplication & delta tracking.
// ----------------------------------------------------------------------------
template <typename AssetT, typename Tag>
class AssetPool
{
public:
  using HandleType = Core::Handle<Tag>;

  HandleType Add( AssetT && iAsset, const std::string & iKey = "" )
  {
    if ( !iKey.empty() )
    {
      auto it = _KeyToHandle.find(iKey);
      if ( it != _KeyToHandle.end() && _Allocator.IsAlive(it->second) )
        return it->second;
    }

    const HandleType handle = _Allocator.Allocate();
    _Storage.Emplace(handle, std::move(iAsset));

    if ( !iKey.empty() )
    {
      _KeyToHandle[iKey] = handle;
      _HandleToKey.Emplace(handle, iKey);
    }

    _Dirty.insert(handle);
    return handle;
  }

  bool Remove( HandleType iHandle )
  {
    if ( !_Allocator.IsAlive(iHandle) )
      return false;

    if ( const std::string * key = _HandleToKey.TryGet(iHandle) )
    {
      _KeyToHandle.erase(*key);
      _HandleToKey.Remove(iHandle);
    }

    _Storage.Remove(iHandle);
    _Allocator.Release(iHandle);
    _Dirty.erase(iHandle);
    _Removed.push_back(iHandle);
    return true;
  }

  bool IsAlive( HandleType iHandle ) const noexcept { return _Allocator.IsAlive(iHandle); }

  AssetT * Get( HandleType iHandle ) noexcept
  {
    return _Allocator.IsAlive(iHandle) ? _Storage.TryGet(iHandle) : nullptr;
  }

  const AssetT * Get( HandleType iHandle ) const noexcept
  {
    return _Allocator.IsAlive(iHandle) ? _Storage.TryGet(iHandle) : nullptr;
  }

  HandleType Find( const std::string & iKey ) const
  {
    auto it = _KeyToHandle.find(iKey);
    if ( ( it != _KeyToHandle.end() ) && _Allocator.IsAlive(it->second) )
      return it->second;
    return HandleType::Invalid();
  }

  void MarkDirty( HandleType iHandle )
  {
    if ( _Allocator.IsAlive(iHandle) )
      _Dirty.insert(iHandle);
  }

  std::vector<HandleType> ConsumeDirty()
  {
    std::vector<HandleType> out(_Dirty.begin(), _Dirty.end());
    _Dirty.clear();
    return out;
  }

  std::vector<HandleType> ConsumeRemoved()
  {
    std::vector<HandleType> out;
    out.swap(_Removed);
    return out;
  }

  void Clear()
  {
    _Allocator.Clear();
    _Storage.Clear();
    _HandleToKey.Clear();
    _KeyToHandle.clear();
    _Dirty.clear();
    _Removed.clear();
  }

  uint32_t Size() const noexcept { return _Storage.Size(); }
  const std::vector<HandleType> & Handles() const noexcept { return _Storage.Handles(); }
  const std::vector<AssetT>     & Data()    const noexcept { return _Storage.Data();    }

private:
  Core::HandleAllocator<Tag>              _Allocator;
  Core::SparseSet<AssetT, Tag>            _Storage;
  Core::SparseSet<std::string, Tag>       _HandleToKey;
  std::unordered_map<std::string, HandleType> _KeyToHandle;
  std::unordered_set<HandleType>          _Dirty;
  std::vector<HandleType>                 _Removed;
};

// ----------------------------------------------------------------------------
// Registry
// Central owner of immutable/shared engine assets with dirty delta tracking.
// ----------------------------------------------------------------------------
class Registry
{
public:
  Registry() = default;
  ~Registry() = default;

  void Clear();

  // Meshes
  Core::MeshHandle AddMesh( Mesh && iMesh, const std::string & iKey = "" );
  bool             RemoveMesh( Core::MeshHandle iHandle );
  const Mesh     * GetMesh( Core::MeshHandle iHandle ) const noexcept;
  Core::MeshHandle FindMesh( const std::string & iKey ) const;
  void             MarkMeshDirty( Core::MeshHandle iHandle );
  uint32_t         MeshCount() const noexcept { return _Meshes.Size(); }
  const std::vector<Core::MeshHandle> & MeshHandles() const noexcept { return _Meshes.Handles(); }

  // Materials
  Core::MaterialHandle AddMaterial( Material && iMaterial, const std::string & iKey = "" );
  bool                 RemoveMaterial( Core::MaterialHandle iHandle );
  Material           * GetMaterial( Core::MaterialHandle iHandle ) noexcept;
  const Material     * GetMaterial( Core::MaterialHandle iHandle ) const noexcept;
  Core::MaterialHandle FindMaterial( const std::string & iKey ) const;
  void                 MarkMaterialDirty( Core::MaterialHandle iHandle );
  uint32_t             MaterialCount() const noexcept { return _Materials.Size(); }
  const std::vector<Core::MaterialHandle> & MaterialHandles() const noexcept { return _Materials.Handles(); }

  // Textures
  Core::TextureHandle AddTexture( Texture && iTexture, const std::string & iKey = "" );
  bool                RemoveTexture( Core::TextureHandle iHandle );
  Texture           * GetTexture( Core::TextureHandle iHandle ) noexcept;
  const Texture     * GetTexture( Core::TextureHandle iHandle ) const noexcept;
  Core::TextureHandle FindTexture( const std::string & iKey ) const;
  void                MarkTextureDirty( Core::TextureHandle iHandle );
  uint32_t            TextureCount() const noexcept { return _Textures.Size(); }
  const std::vector<Core::TextureHandle> & TextureHandles() const noexcept { return _Textures.Handles(); }

  // Skeletons
  Core::SkeletonHandle AddSkeleton( Skeleton && iSkeleton, const std::string & iKey = "" );
  bool                 RemoveSkeleton( Core::SkeletonHandle iHandle );
  Skeleton           * GetSkeleton( Core::SkeletonHandle iHandle ) noexcept { return _Skeletons.Get(iHandle); }
  const Skeleton     * GetSkeleton( Core::SkeletonHandle iHandle ) const noexcept;
  Core::SkeletonHandle FindSkeleton( const std::string & iKey ) const;
  uint32_t             SkeletonCount() const noexcept { return _Skeletons.Size(); }
  const std::vector<Core::SkeletonHandle> & SkeletonHandles() const noexcept { return _Skeletons.Handles(); }

  // Animation Clips
  Core::AnimClipHandle AddAnimClip( AnimationClip && iClip, const std::string & iKey = "" );
  bool                 RemoveAnimClip( Core::AnimClipHandle iHandle );
  AnimationClip      * GetAnimClip( Core::AnimClipHandle iHandle ) noexcept { return _AnimClips.Get(iHandle); }
  const AnimationClip * GetAnimClip( Core::AnimClipHandle iHandle ) const noexcept;
  Core::AnimClipHandle FindAnimClip( const std::string & iKey ) const;
  uint32_t             AnimClipCount() const noexcept { return _AnimClips.Size(); }
  const std::vector<Core::AnimClipHandle> & AnimClipHandles() const noexcept { return _AnimClips.Handles(); }

  // Environment Maps
  Core::EnvMapHandle AddEnvMap( EnvMap && iEnvMap, const std::string & iKey = "" );
  bool               RemoveEnvMap( Core::EnvMapHandle iHandle );
  const EnvMap     * GetEnvMap( Core::EnvMapHandle iHandle ) const noexcept;
  Core::EnvMapHandle FindEnvMap( const std::string & iKey ) const;
  void               MarkEnvMapDirty( Core::EnvMapHandle iHandle ) { _EnvMaps.MarkDirty(iHandle); }
  uint32_t           EnvMapCount() const noexcept { return _EnvMaps.Size(); }
  const std::vector<Core::EnvMapHandle> & EnvMapHandles() const noexcept { return _EnvMaps.Handles(); }

  // Delta Tracking for Render::Extractor / Render::GpuScene
  std::vector<Core::MeshHandle>     ConsumeDirtyMeshes()      { return _Meshes.ConsumeDirty();      }
  std::vector<Core::MeshHandle>     ConsumeRemovedMeshes()    { return _Meshes.ConsumeRemoved();    }
  std::vector<Core::MaterialHandle> ConsumeDirtyMaterials()   { return _Materials.ConsumeDirty();   }
  std::vector<Core::MaterialHandle> ConsumeRemovedMaterials() { return _Materials.ConsumeRemoved(); }
  std::vector<Core::TextureHandle>  ConsumeDirtyTextures()    { return _Textures.ConsumeDirty();    }
  std::vector<Core::TextureHandle>  ConsumeRemovedTextures()  { return _Textures.ConsumeRemoved();  }
  std::vector<Core::EnvMapHandle>   ConsumeDirtyEnvMaps()     { return _EnvMaps.ConsumeDirty();     }

private:
  AssetPool<Mesh, Core::MeshTag>              _Meshes;
  AssetPool<Material, Core::MaterialTag>      _Materials;
  AssetPool<Texture, Core::TextureTag>        _Textures;
  AssetPool<Skeleton, Core::SkeletonTag>      _Skeletons;
  AssetPool<AnimationClip, Core::AnimClipTag> _AnimClips;
  AssetPool<EnvMap, Core::EnvMapTag>          _EnvMaps;
};

} // namespace RTRT::Assets

#endif /* _RTRT_Assets_Registry_ */
