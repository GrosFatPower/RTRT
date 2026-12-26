#include <RTRT/World/ComponentPool.h>

#include <nlohmann/json.hpp>

namespace RTRT::World
{

namespace
{

using Json = nlohmann::json;

Json & AsJsonMut( void * iOpaque )
{
  return *static_cast<Json *>(iOpaque);
}

const Json & AsJsonConst( const void * iOpaque )
{
  return *static_cast<const Json *>(iOpaque);
}

} // namespace

// ----------------------------------------------------------------------------
// JsonArchiveWriter
// ----------------------------------------------------------------------------
void JsonArchiveWriter::WriteBool( const char * iKey, bool iValue )
{
  if ( _OpaqueJson && iKey )
    AsJsonMut(_OpaqueJson)[iKey] = iValue;
}

void JsonArchiveWriter::WriteInt( const char * iKey, int iValue )
{
  if ( _OpaqueJson && iKey )
    AsJsonMut(_OpaqueJson)[iKey] = iValue;
}

void JsonArchiveWriter::WriteUInt32( const char * iKey, uint32_t iValue )
{
  if ( _OpaqueJson && iKey )
    AsJsonMut(_OpaqueJson)[iKey] = iValue;
}

void JsonArchiveWriter::WriteUInt64( const char * iKey, uint64_t iValue )
{
  if ( _OpaqueJson && iKey )
    AsJsonMut(_OpaqueJson)[iKey] = iValue;
}

void JsonArchiveWriter::WriteFloat( const char * iKey, float iValue )
{
  if ( _OpaqueJson && iKey )
    AsJsonMut(_OpaqueJson)[iKey] = iValue;
}

void JsonArchiveWriter::WriteString( const char * iKey, const std::string & iValue )
{
  if ( _OpaqueJson && iKey )
    AsJsonMut(_OpaqueJson)[iKey] = iValue;
}

void JsonArchiveWriter::WriteVec2( const char * iKey, const Vec2 & iValue )
{
  if ( _OpaqueJson && iKey )
    AsJsonMut(_OpaqueJson)[iKey] = Json::array({ iValue.x, iValue.y });
}

void JsonArchiveWriter::WriteVec3( const char * iKey, const Vec3 & iValue )
{
  if ( _OpaqueJson && iKey )
    AsJsonMut(_OpaqueJson)[iKey] = Json::array({ iValue.x, iValue.y, iValue.z });
}

void JsonArchiveWriter::WriteVec4( const char * iKey, const Vec4 & iValue )
{
  if ( _OpaqueJson && iKey )
    AsJsonMut(_OpaqueJson)[iKey] = Json::array({ iValue.x, iValue.y, iValue.z, iValue.w });
}

// ----------------------------------------------------------------------------
// JsonArchiveReader
// ----------------------------------------------------------------------------
bool JsonArchiveReader::HasKey( const char * iKey ) const
{
  if ( !_OpaqueJson || !iKey )
    return false;
  const Json & j = AsJsonConst(_OpaqueJson);
  return j.is_object() && j.contains(iKey);
}

bool JsonArchiveReader::ReadBool( const char * iKey, bool iDefault ) const
{
  if ( !HasKey(iKey) )
    return iDefault;
  const Json & v = AsJsonConst(_OpaqueJson)[iKey];
  return v.is_boolean() ? v.get<bool>() : iDefault;
}

int JsonArchiveReader::ReadInt( const char * iKey, int iDefault ) const
{
  if ( !HasKey(iKey) )
    return iDefault;
  const Json & v = AsJsonConst(_OpaqueJson)[iKey];
  return v.is_number_integer() ? v.get<int>() : iDefault;
}

uint32_t JsonArchiveReader::ReadUInt32( const char * iKey, uint32_t iDefault ) const
{
  if ( !HasKey(iKey) )
    return iDefault;
  const Json & v = AsJsonConst(_OpaqueJson)[iKey];
  return v.is_number_unsigned() || v.is_number_integer() ? v.get<uint32_t>() : iDefault;
}

uint64_t JsonArchiveReader::ReadUInt64( const char * iKey, uint64_t iDefault ) const
{
  if ( !HasKey(iKey) )
    return iDefault;
  const Json & v = AsJsonConst(_OpaqueJson)[iKey];
  return v.is_number_unsigned() || v.is_number_integer() ? v.get<uint64_t>() : iDefault;
}

float JsonArchiveReader::ReadFloat( const char * iKey, float iDefault ) const
{
  if ( !HasKey(iKey) )
    return iDefault;
  const Json & v = AsJsonConst(_OpaqueJson)[iKey];
  return v.is_number() ? v.get<float>() : iDefault;
}

std::string JsonArchiveReader::ReadString( const char * iKey, const std::string & iDefault ) const
{
  if ( !HasKey(iKey) )
    return iDefault;
  const Json & v = AsJsonConst(_OpaqueJson)[iKey];
  return v.is_string() ? v.get<std::string>() : iDefault;
}

Vec2 JsonArchiveReader::ReadVec2( const char * iKey, const Vec2 & iDefault ) const
{
  if ( !HasKey(iKey) )
    return iDefault;
  const Json & v = AsJsonConst(_OpaqueJson)[iKey];
  if ( !v.is_array() || ( v.size() < 2u ) )
    return iDefault;
  return Vec2(v[0].get<float>(), v[1].get<float>());
}

Vec3 JsonArchiveReader::ReadVec3( const char * iKey, const Vec3 & iDefault ) const
{
  if ( !HasKey(iKey) )
    return iDefault;
  const Json & v = AsJsonConst(_OpaqueJson)[iKey];
  if ( !v.is_array() || ( v.size() < 3u ) )
    return iDefault;
  return Vec3(v[0].get<float>(), v[1].get<float>(), v[2].get<float>());
}

Vec4 JsonArchiveReader::ReadVec4( const char * iKey, const Vec4 & iDefault ) const
{
  if ( !HasKey(iKey) )
    return iDefault;
  const Json & v = AsJsonConst(_OpaqueJson)[iKey];
  if ( !v.is_array() || ( v.size() < 4u ) )
    return iDefault;
  return Vec4(v[0].get<float>(), v[1].get<float>(), v[2].get<float>(), v[3].get<float>());
}

} // namespace RTRT::World
