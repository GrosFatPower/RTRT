#include <RTRT/Assets/Registry.h>

namespace RTRT::Assets
{

// ----------------------------------------------------------------------------
// Clear
// ----------------------------------------------------------------------------
void Registry::Clear()
{
  _Meshes.Clear();
  _Materials.Clear();
  _Textures.Clear();
  _Skeletons.Clear();
  _AnimClips.Clear();
  _EnvMaps.Clear();
}

// ----------------------------------------------------------------------------
// Meshes
// ----------------------------------------------------------------------------
Core::MeshHandle Registry::AddMesh( Mesh && iMesh, const std::string & iKey )
{
  if ( !iMesh._Vertices.empty() )
    iMesh.ComputeBounds();
  const std::string key = !iKey.empty() ? iKey : ( !iMesh._SourcePath.empty() ? iMesh._SourcePath : iMesh._Name );
  return _Meshes.Add(std::move(iMesh), key);
}

bool Registry::RemoveMesh( Core::MeshHandle iHandle )
{
  return _Meshes.Remove(iHandle);
}

const Mesh * Registry::GetMesh( Core::MeshHandle iHandle ) const noexcept
{
  return _Meshes.Get(iHandle);
}

Core::MeshHandle Registry::FindMesh( const std::string & iKey ) const
{
  return _Meshes.Find(iKey);
}

void Registry::MarkMeshDirty( Core::MeshHandle iHandle )
{
  _Meshes.MarkDirty(iHandle);
}

// ----------------------------------------------------------------------------
// Materials
// ----------------------------------------------------------------------------
Core::MaterialHandle Registry::AddMaterial( Material && iMaterial, const std::string & iKey )
{
  const std::string key = !iKey.empty() ? iKey : iMaterial._Name;
  return _Materials.Add(std::move(iMaterial), key);
}

bool Registry::RemoveMaterial( Core::MaterialHandle iHandle )
{
  return _Materials.Remove(iHandle);
}

Material * Registry::GetMaterial( Core::MaterialHandle iHandle ) noexcept
{
  return _Materials.Get(iHandle);
}

const Material * Registry::GetMaterial( Core::MaterialHandle iHandle ) const noexcept
{
  return _Materials.Get(iHandle);
}

Core::MaterialHandle Registry::FindMaterial( const std::string & iKey ) const
{
  return _Materials.Find(iKey);
}

void Registry::MarkMaterialDirty( Core::MaterialHandle iHandle )
{
  _Materials.MarkDirty(iHandle);
}

// ----------------------------------------------------------------------------
// Textures
// ----------------------------------------------------------------------------
Core::TextureHandle Registry::AddTexture( Texture && iTexture, const std::string & iKey )
{
  const std::string key = !iKey.empty() ? iKey : ( !iTexture._SourcePath.empty() ? iTexture._SourcePath : iTexture._Name );
  return _Textures.Add(std::move(iTexture), key);
}

bool Registry::RemoveTexture( Core::TextureHandle iHandle )
{
  return _Textures.Remove(iHandle);
}

Texture * Registry::GetTexture( Core::TextureHandle iHandle ) noexcept
{
  return _Textures.Get(iHandle);
}

const Texture * Registry::GetTexture( Core::TextureHandle iHandle ) const noexcept
{
  return _Textures.Get(iHandle);
}

Core::TextureHandle Registry::FindTexture( const std::string & iKey ) const
{
  return _Textures.Find(iKey);
}

void Registry::MarkTextureDirty( Core::TextureHandle iHandle )
{
  _Textures.MarkDirty(iHandle);
}

// ----------------------------------------------------------------------------
// Skeletons
// ----------------------------------------------------------------------------
Core::SkeletonHandle Registry::AddSkeleton( Skeleton && iSkeleton, const std::string & iKey )
{
  const std::string key = !iKey.empty() ? iKey : iSkeleton._Name;
  return _Skeletons.Add(std::move(iSkeleton), key);
}

bool Registry::RemoveSkeleton( Core::SkeletonHandle iHandle )
{
  return _Skeletons.Remove(iHandle);
}

const Skeleton * Registry::GetSkeleton( Core::SkeletonHandle iHandle ) const noexcept
{
  return _Skeletons.Get(iHandle);
}

Core::SkeletonHandle Registry::FindSkeleton( const std::string & iKey ) const
{
  return _Skeletons.Find(iKey);
}

// ----------------------------------------------------------------------------
// Animation Clips
// ----------------------------------------------------------------------------
Core::AnimClipHandle Registry::AddAnimClip( AnimationClip && iClip, const std::string & iKey )
{
  const std::string key = !iKey.empty() ? iKey : iClip._Name;
  return _AnimClips.Add(std::move(iClip), key);
}

bool Registry::RemoveAnimClip( Core::AnimClipHandle iHandle )
{
  return _AnimClips.Remove(iHandle);
}

const AnimationClip * Registry::GetAnimClip( Core::AnimClipHandle iHandle ) const noexcept
{
  return _AnimClips.Get(iHandle);
}

Core::AnimClipHandle Registry::FindAnimClip( const std::string & iKey ) const
{
  return _AnimClips.Find(iKey);
}

// ----------------------------------------------------------------------------
// Environment Maps
// ----------------------------------------------------------------------------
Core::EnvMapHandle Registry::AddEnvMap( EnvMap && iEnvMap, const std::string & iKey )
{
  const std::string key = !iKey.empty() ? iKey : ( !iEnvMap._SourcePath.empty() ? iEnvMap._SourcePath : iEnvMap._Name );
  return _EnvMaps.Add(std::move(iEnvMap), key);
}

bool Registry::RemoveEnvMap( Core::EnvMapHandle iHandle )
{
  return _EnvMaps.Remove(iHandle);
}

const EnvMap * Registry::GetEnvMap( Core::EnvMapHandle iHandle ) const noexcept
{
  return _EnvMaps.Get(iHandle);
}

Core::EnvMapHandle Registry::FindEnvMap( const std::string & iKey ) const
{
  return _EnvMaps.Find(iKey);
}

} // namespace RTRT::Assets
