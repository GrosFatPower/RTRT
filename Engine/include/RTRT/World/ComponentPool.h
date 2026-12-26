#ifndef _RTRT_World_ComponentPool_
#define _RTRT_World_ComponentPool_

#include <RTRT/Core/Handle.h>
#include <RTRT/Core/SparseSet.h>

#include "MathUtil.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <typeindex>

namespace RTRT::World
{

// ----------------------------------------------------------------------------
// JsonArchiveWriter / JsonArchiveReader
// Opaque JSON field readers/writers keeping nlohmann_json out of public headers.
// ----------------------------------------------------------------------------
class JsonArchiveWriter
{
public:
  explicit JsonArchiveWriter( void * iOpaqueJson ) noexcept : _OpaqueJson(iOpaqueJson) {}

  void WriteBool( const char * iKey, bool iValue );
  void WriteInt( const char * iKey, int iValue );
  void WriteUInt32( const char * iKey, uint32_t iValue );
  void WriteUInt64( const char * iKey, uint64_t iValue );
  void WriteFloat( const char * iKey, float iValue );
  void WriteString( const char * iKey, const std::string & iValue );
  void WriteVec2( const char * iKey, const Vec2 & iValue );
  void WriteVec3( const char * iKey, const Vec3 & iValue );
  void WriteVec4( const char * iKey, const Vec4 & iValue );

  void * GetOpaque() const noexcept { return _OpaqueJson; }

private:
  void * _OpaqueJson = nullptr;
};

class JsonArchiveReader
{
public:
  explicit JsonArchiveReader( const void * iOpaqueJson ) noexcept : _OpaqueJson(iOpaqueJson) {}

  bool        HasKey( const char * iKey ) const;
  bool        ReadBool( const char * iKey, bool iDefault = false ) const;
  int         ReadInt( const char * iKey, int iDefault = 0 ) const;
  uint32_t    ReadUInt32( const char * iKey, uint32_t iDefault = 0u ) const;
  uint64_t    ReadUInt64( const char * iKey, uint64_t iDefault = 0u ) const;
  float       ReadFloat( const char * iKey, float iDefault = 0.0f ) const;
  std::string ReadString( const char * iKey, const std::string & iDefault = "" ) const;
  Vec2        ReadVec2( const char * iKey, const Vec2 & iDefault = Vec2(0.0f) ) const;
  Vec3        ReadVec3( const char * iKey, const Vec3 & iDefault = Vec3(0.0f) ) const;
  Vec4        ReadVec4( const char * iKey, const Vec4 & iDefault = Vec4(0.0f) ) const;

  const void * GetOpaque() const noexcept { return _OpaqueJson; }

private:
  const void * _OpaqueJson = nullptr;
};

// ----------------------------------------------------------------------------
// ComponentHooks<T>
// Optional JSON persistence callbacks for custom component pools.
// ----------------------------------------------------------------------------
template <typename T>
struct ComponentHooks
{
  std::function<void( const T &, JsonArchiveWriter & )>       _Serialize;
  std::function<void( T &, const JsonArchiveReader & )>       _Deserialize;
};

// ----------------------------------------------------------------------------
// IComponentPool
// Type-erased sparse-set pool managed by EntityWorld.
// ----------------------------------------------------------------------------
class IComponentPool
{
public:
  virtual ~IComponentPool() = default;

  virtual const std::string & TypeName() const noexcept = 0;
  virtual std::type_index     TypeIndex() const noexcept = 0;

  virtual bool     Has( Core::EntityHandle iEntity ) const noexcept = 0;
  virtual bool     Remove( Core::EntityHandle iEntity ) = 0;
  virtual void     Clear() = 0;
  virtual uint32_t Size() const noexcept = 0;

  virtual bool CanSerialize() const noexcept = 0;
  virtual bool SerializeEntity( Core::EntityHandle iEntity, JsonArchiveWriter & ioWriter ) const = 0;
  virtual bool DeserializeEntity( Core::EntityHandle iEntity, const JsonArchiveReader & iReader ) = 0;
  virtual bool CloneEntity( Core::EntityHandle iSrc, Core::EntityHandle iDst ) = 0;
};

// ----------------------------------------------------------------------------
// SparseComponentPool<T>
// ----------------------------------------------------------------------------
template <typename T>
class SparseComponentPool final : public IComponentPool
{
public:
  SparseComponentPool( std::string iTypeName, ComponentHooks<T> iHooks = {} )
    : _TypeName(std::move(iTypeName))
    , _Hooks(std::move(iHooks))
  {
  }

  const std::string & TypeName() const noexcept override { return _TypeName; }
  std::type_index     TypeIndex() const noexcept override { return std::type_index(typeid(T)); }

  bool     Has( Core::EntityHandle iEntity ) const noexcept override { return _Storage.Has(iEntity); }
  bool     Remove( Core::EntityHandle iEntity ) override { return _Storage.Remove(iEntity); }
  void     Clear() override { _Storage.Clear(); }
  uint32_t Size() const noexcept override { return _Storage.Size(); }

  bool CanSerialize() const noexcept override
  {
    return static_cast<bool>(_Hooks._Serialize) && static_cast<bool>(_Hooks._Deserialize);
  }

  bool SerializeEntity( Core::EntityHandle iEntity, JsonArchiveWriter & ioWriter ) const override
  {
    if ( !CanSerialize() )
      return false;
    const T * comp = _Storage.TryGet(iEntity);
    if ( !comp )
      return false;
    _Hooks._Serialize(*comp, ioWriter);
    return true;
  }

  bool DeserializeEntity( Core::EntityHandle iEntity, const JsonArchiveReader & iReader ) override
  {
    if ( !CanSerialize() )
      return false;
    T value{};
    _Hooks._Deserialize(value, iReader);
    _Storage.Emplace(iEntity, std::move(value));
    return true;
  }

  bool CloneEntity( Core::EntityHandle iSrc, Core::EntityHandle iDst ) override
  {
    const T * src = _Storage.TryGet(iSrc);
    if ( !src )
      return false;
    const T copy = *src;
    _Storage.Emplace(iDst, copy);
    return true;
  }

  void SetHooks( ComponentHooks<T> iHooks )
  {
    if ( iHooks._Serialize )
      _Hooks._Serialize = std::move(iHooks._Serialize);
    if ( iHooks._Deserialize )
      _Hooks._Deserialize = std::move(iHooks._Deserialize);
  }

  Core::SparseSet<T, Core::EntityTag>       & Storage() noexcept { return _Storage; }
  const Core::SparseSet<T, Core::EntityTag> & Storage() const noexcept { return _Storage; }

private:
  std::string                         _TypeName;
  ComponentHooks<T>                   _Hooks;
  Core::SparseSet<T, Core::EntityTag> _Storage;
};

} // namespace RTRT::World

#endif /* _RTRT_World_ComponentPool_ */
