#include <RTRT/Assets/Vfs.h>

#include "PathUtils.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>

namespace RTRT::Assets
{

namespace
{

constexpr uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr uint64_t kFnvPrime       = 1099511628211ULL;

uint64_t ComputeFnv1a64( const uint8_t * iData, size_t iSize )
{
  uint64_t h = kFnvOffsetBasis;
  for ( size_t i = 0u; i < iSize; ++i )
  {
    h ^= static_cast<uint64_t>(iData[i]);
    h *= kFnvPrime;
  }
  return h;
}

void WriteU32( std::ofstream & ioOut, uint32_t iVal )
{
  const uint8_t b[4] = {
    static_cast<uint8_t>( iVal        & 0xFFu),
    static_cast<uint8_t>((iVal >> 8)  & 0xFFu),
    static_cast<uint8_t>((iVal >> 16) & 0xFFu),
    static_cast<uint8_t>((iVal >> 24) & 0xFFu)
  };
  ioOut.write(reinterpret_cast<const char *>(b), 4);
}

void WriteU64( std::ofstream & ioOut, uint64_t iVal )
{
  uint8_t b[8];
  for ( int i = 0; i < 8; ++i )
    b[i] = static_cast<uint8_t>((iVal >> (i * 8)) & 0xFFu);
  ioOut.write(reinterpret_cast<const char *>(b), 8);
}

bool ReadU32( std::ifstream & ioIn, uint32_t & oVal )
{
  uint8_t b[4];
  if ( !ioIn.read(reinterpret_cast<char *>(b), 4) )
    return false;
  oVal = (static_cast<uint32_t>(b[0]))
       | (static_cast<uint32_t>(b[1]) << 8)
       | (static_cast<uint32_t>(b[2]) << 16)
       | (static_cast<uint32_t>(b[3]) << 24);
  return true;
}

bool ReadU64( std::ifstream & ioIn, uint64_t & oVal )
{
  uint8_t b[8];
  if ( !ioIn.read(reinterpret_cast<char *>(b), 8) )
    return false;
  uint64_t v = 0u;
  for ( int i = 0; i < 8; ++i )
    v |= static_cast<uint64_t>(b[i]) << (i * 8);
  oVal = v;
  return true;
}

} // namespace

// ----------------------------------------------------------------------------
// PakArchive
// ----------------------------------------------------------------------------
PakArchive::PakArchive() = default;
PakArchive::~PakArchive() = default;
PakArchive::PakArchive( PakArchive && iOther ) noexcept = default;
PakArchive & PakArchive::operator=( PakArchive && iOther ) noexcept = default;

bool PakArchive::Open( const std::string & iPakPath, std::string * oError )
{
  Close();

  std::ifstream in(iPakPath, std::ios::binary | std::ios::ate);
  if ( !in.is_open() )
  {
    if ( oError )
      *oError = "PakArchive::Open failed: unable to open '" + iPakPath + "'.";
    return false;
  }

  const std::streamoff fileSizeOff = in.tellg();
  if ( fileSizeOff < 24 )
  {
    if ( oError )
      *oError = "PakArchive::Open failed: archive '" + iPakPath + "' is too small.";
    return false;
  }
  const uint64_t fileSize = static_cast<uint64_t>(fileSizeOff);
  in.seekg(0, std::ios::beg);

  char magic[8] = {};
  if ( !in.read(magic, 8) || ( std::memcmp(magic, kMagic, 8) != 0 ) )
  {
    if ( oError )
      *oError = "PakArchive::Open failed: invalid magic header in '" + iPakPath + "'.";
    return false;
  }

  uint32_t version    = 0u;
  uint32_t entryCount = 0u;
  uint64_t tocOffset  = 0u;
  if ( !ReadU32(in, version) || !ReadU32(in, entryCount) || !ReadU64(in, tocOffset) )
  {
    if ( oError )
      *oError = "PakArchive::Open failed: truncated header in '" + iPakPath + "'.";
    return false;
  }

  if ( version != kVersion )
  {
    if ( oError )
      *oError = "PakArchive::Open failed: unsupported version in '" + iPakPath + "'.";
    return false;
  }

  if ( ( tocOffset < 24u ) || ( tocOffset > fileSize ) )
  {
    if ( oError )
      *oError = "PakArchive::Open failed: invalid TOC offset in '" + iPakPath + "'.";
    return false;
  }

  in.seekg(static_cast<std::streamoff>(tocOffset), std::ios::beg);

  std::vector<PakEntry> entries;
  entries.reserve(entryCount);
  std::unordered_map<std::string, size_t> lookup;
  lookup.reserve(entryCount);

  for ( uint32_t i = 0u; i < entryCount; ++i )
  {
    uint32_t pathLen = 0u;
    if ( !ReadU32(in, pathLen) || ( pathLen > ( 64u * 1024u ) ) )
    {
      if ( oError )
        *oError = "PakArchive::Open failed: invalid entry path length in '" + iPakPath + "'.";
      return false;
    }

    PakEntry entry;
    entry._Path.resize(pathLen);
    if ( ( pathLen > 0u ) && !in.read(entry._Path.data(), static_cast<std::streamsize>(pathLen)) )
    {
      if ( oError )
        *oError = "PakArchive::Open failed: truncated entry path in '" + iPakPath + "'.";
      return false;
    }

    if ( !ReadU64(in, entry._Offset) || !ReadU64(in, entry._Size) || !ReadU64(in, entry._Hash) )
    {
      if ( oError )
        *oError = "PakArchive::Open failed: truncated entry metadata in '" + iPakPath + "'.";
      return false;
    }

    if ( ( entry._Offset > tocOffset ) || ( entry._Size > ( tocOffset - entry._Offset ) ) )
    {
      if ( oError )
        *oError = "PakArchive::Open failed: entry payload out of bounds for '" + entry._Path + "'.";
      return false;
    }

    entry._Path = Vfs::NormalizePath(entry._Path);
    const size_t idx = entries.size();
    lookup[entry._Path] = idx;
    entries.push_back(std::move(entry));
  }

  _ArchivePath = iPakPath;
  _Entries     = std::move(entries);
  _Lookup      = std::move(lookup);
  _IsOpen      = true;
  return true;
}

void PakArchive::Close()
{
  _ArchivePath.clear();
  _Entries.clear();
  _Lookup.clear();
  _IsOpen = false;
}

bool PakArchive::IsOpen() const
{
  return _IsOpen;
}

bool PakArchive::Exists( const std::string & iVirtualPath ) const
{
  if ( !_IsOpen )
    return false;
  const std::string key = Vfs::NormalizePath(iVirtualPath);
  return _Lookup.find(key) != _Lookup.end();
}

bool PakArchive::ReadBytes( const std::string & iVirtualPath, std::vector<uint8_t> & oData ) const
{
  oData.clear();
  if ( !_IsOpen )
    return false;

  const std::string key = Vfs::NormalizePath(iVirtualPath);
  const auto it = _Lookup.find(key);
  if ( it == _Lookup.end() )
    return false;

  const PakEntry & entry = _Entries[it->second];
  if ( entry._Size > static_cast<uint64_t>(std::numeric_limits<size_t>::max()) )
    return false;

  if ( entry._Size == 0u )
    return true;

  std::ifstream in(_ArchivePath, std::ios::binary);
  if ( !in.is_open() )
    return false;

  in.seekg(static_cast<std::streamoff>(entry._Offset), std::ios::beg);
  oData.resize(static_cast<size_t>(entry._Size));
  if ( !in.read(reinterpret_cast<char *>(oData.data()), static_cast<std::streamsize>(entry._Size)) )
  {
    oData.clear();
    return false;
  }

  return true;
}

bool PakArchive::BuildFromDirectory( const std::string & iSourceDir,
                                     const std::string & iOutPakPath,
                                     std::string *       oError )
{
  std::error_code ec;
  const std::filesystem::path root(iSourceDir);
  if ( !std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec) )
  {
    if ( oError )
      *oError = "PakArchive::BuildFromDirectory failed: source directory '" + iSourceDir + "' does not exist.";
    return false;
  }

  std::vector<std::pair<std::string, std::string>> fileList;
  for ( const auto & dirEntry : std::filesystem::recursive_directory_iterator(root, ec) )
  {
    if ( ec )
      break;
    if ( !dirEntry.is_regular_file(ec) )
      continue;
    const std::filesystem::path relPath = std::filesystem::relative(dirEntry.path(), root, ec);
    if ( ec )
      continue;
    fileList.emplace_back(Vfs::NormalizePath(relPath.generic_string()), dirEntry.path().string());
  }

  std::sort(fileList.begin(), fileList.end(),
    []( const auto & iA, const auto & iB ) { return iA.first < iB.first; });

  return BuildFromFiles(fileList, iOutPakPath, oError);
}

bool PakArchive::BuildFromFiles( const std::vector<std::pair<std::string, std::string>> & iVirtualToDiskPaths,
                                 const std::string &                                      iOutPakPath,
                                 std::string *                                            oError )
{
  const std::filesystem::path outPath(iOutPakPath);
  if ( outPath.has_parent_path() )
  {
    std::error_code ec;
    std::filesystem::create_directories(outPath.parent_path(), ec);
  }

  std::ofstream out(iOutPakPath, std::ios::binary | std::ios::trunc);
  if ( !out.is_open() )
  {
    if ( oError )
      *oError = "PakArchive::BuildFromFiles failed: unable to create '" + iOutPakPath + "'.";
    return false;
  }

  // Reserve header space (patched once tocOffset is known)
  out.write(kMagic, 8);
  WriteU32(out, kVersion);
  WriteU32(out, static_cast<uint32_t>(iVirtualToDiskPaths.size()));
  WriteU64(out, 0u);

  std::vector<PakEntry> entries;
  entries.reserve(iVirtualToDiskPaths.size());
  std::vector<uint8_t> buffer;

  uint64_t currentOffset = 24u;
  for ( const auto & [virtPath, diskPath] : iVirtualToDiskPaths )
  {
    std::ifstream in(diskPath, std::ios::binary | std::ios::ate);
    if ( !in.is_open() )
    {
      if ( oError )
        *oError = "PakArchive::BuildFromFiles failed: unable to read '" + diskPath + "'.";
      return false;
    }

    const std::streamoff sizeOff = in.tellg();
    if ( sizeOff < 0 )
    {
      if ( oError )
        *oError = "PakArchive::BuildFromFiles failed: unable to query size of '" + diskPath + "'.";
      return false;
    }
    const size_t byteSize = static_cast<size_t>(sizeOff);
    in.seekg(0, std::ios::beg);

    buffer.resize(byteSize);
    if ( ( byteSize > 0u ) && !in.read(reinterpret_cast<char *>(buffer.data()), static_cast<std::streamsize>(byteSize)) )
    {
      if ( oError )
        *oError = "PakArchive::BuildFromFiles failed: read error on '" + diskPath + "'.";
      return false;
    }

    if ( byteSize > 0u )
      out.write(reinterpret_cast<const char *>(buffer.data()), static_cast<std::streamsize>(byteSize));

    PakEntry entry;
    entry._Path   = Vfs::NormalizePath(virtPath);
    entry._Offset = currentOffset;
    entry._Size   = static_cast<uint64_t>(byteSize);
    entry._Hash   = ComputeFnv1a64(buffer.data(), byteSize);
    entries.push_back(std::move(entry));

    currentOffset += static_cast<uint64_t>(byteSize);
  }

  const uint64_t tocOffset = currentOffset;
  for ( const PakEntry & entry : entries )
  {
    WriteU32(out, static_cast<uint32_t>(entry._Path.size()));
    if ( !entry._Path.empty() )
      out.write(entry._Path.data(), static_cast<std::streamsize>(entry._Path.size()));
    WriteU64(out, entry._Offset);
    WriteU64(out, entry._Size);
    WriteU64(out, entry._Hash);
  }

  out.seekp(16, std::ios::beg);
  WriteU64(out, tocOffset);
  out.flush();

  if ( !out.good() )
  {
    if ( oError )
      *oError = "PakArchive::BuildFromFiles failed: write error on '" + iOutPakPath + "'.";
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// Vfs
// ----------------------------------------------------------------------------
Vfs::Vfs()
{
#if defined(RTRT_SHIPPING) && RTRT_SHIPPING
  _AllowLooseFiles = false;
#else
  _AllowLooseFiles = true;
#endif
}

Vfs & Vfs::Get()
{
  static Vfs sInstance;
  return sInstance;
}

std::string Vfs::NormalizePath( const std::string & iPath )
{
  std::string out;
  out.reserve(iPath.size());

  bool prevSlash = false;
  for ( char c : iPath )
  {
    char ch = ( c == '\\' ) ? '/' : c;
    if ( ch == '/' )
    {
      if ( prevSlash )
        continue;
      prevSlash = true;
    }
    else
    {
      prevSlash = false;
    }
    out.push_back(ch);
  }

  // Strip leading "./" and "/"
  size_t start = 0u;
  while ( start < out.size() )
  {
    if ( out[start] == '/' )
    {
      ++start;
    }
    else if ( ( ( start + 1u ) < out.size() ) && ( out[start] == '.' ) && ( out[start + 1u] == '/' ) )
    {
      start += 2u;
    }
    else
    {
      break;
    }
  }

  if ( start > 0u )
    out.erase(0u, start);

  // Collapse internal "/./" segments
  size_t pos = 0u;
  while ( ( pos = out.find("/./", pos) ) != std::string::npos )
    out.erase(pos, 2u);

  return out;
}

bool Vfs::MountPak( const std::string & iPakPath, std::string * oError )
{
  auto archive = std::make_unique<PakArchive>();
  if ( !archive->Open(iPakPath, oError) )
    return false;

  std::lock_guard<std::mutex> lock(_Mutex);
  _MountedPaks.push_back(std::move(archive));
  return true;
}

void Vfs::UnmountAll()
{
  std::lock_guard<std::mutex> lock(_Mutex);
  _MountedPaks.clear();
}

void Vfs::SetAllowLooseFiles( bool iAllow )
{
  std::lock_guard<std::mutex> lock(_Mutex);
  _AllowLooseFiles = iAllow;
}

bool Vfs::GetAllowLooseFiles() const
{
  std::lock_guard<std::mutex> lock(_Mutex);
  return _AllowLooseFiles;
}

bool Vfs::Exists( const std::string & iPath ) const
{
  const std::string norm = NormalizePath(iPath);
  bool allowLoose = false;

  {
    std::lock_guard<std::mutex> lock(_Mutex);
    for ( auto it = _MountedPaks.rbegin(); it != _MountedPaks.rend(); ++it )
    {
      if ( ( *it ) && ( *it )->Exists(norm) )
        return true;
    }
    allowLoose = _AllowLooseFiles;
  }

  if ( !allowLoose )
    return false;

  std::error_code ec;
  if ( std::filesystem::exists(iPath, ec) && std::filesystem::is_regular_file(iPath, ec) )
    return true;

  if ( !std::filesystem::path(iPath).is_absolute() )
  {
    ec.clear();
    const std::string repoCandidate = PathUtils::GetRepoPath(norm);
    return std::filesystem::exists(repoCandidate, ec) && std::filesystem::is_regular_file(repoCandidate, ec);
  }

  return false;
}

bool Vfs::ReadBytes( const std::string & iPath, std::vector<uint8_t> & oData ) const
{
  oData.clear();
  const std::string norm = NormalizePath(iPath);
  bool allowLoose = false;

  {
    std::lock_guard<std::mutex> lock(_Mutex);
    for ( auto it = _MountedPaks.rbegin(); it != _MountedPaks.rend(); ++it )
    {
      if ( ( *it ) && ( *it )->Exists(norm) )
        return ( *it )->ReadBytes(norm, oData);
    }
    allowLoose = _AllowLooseFiles;
  }

  if ( !allowLoose )
    return false;

  std::ifstream in(iPath, std::ios::binary | std::ios::ate);
  if ( !in.is_open() && !std::filesystem::path(iPath).is_absolute() )
    in.open(PathUtils::GetRepoPath(norm), std::ios::binary | std::ios::ate);
  if ( !in.is_open() )
    return false;

  const std::streamoff sizeOff = in.tellg();
  if ( sizeOff < 0 )
    return false;

  const size_t byteSize = static_cast<size_t>(sizeOff);
  in.seekg(0, std::ios::beg);
  oData.resize(byteSize);
  if ( ( byteSize > 0u ) && !in.read(reinterpret_cast<char *>(oData.data()), static_cast<std::streamsize>(byteSize)) )
  {
    oData.clear();
    return false;
  }

  return true;
}

bool Vfs::ReadText( const std::string & iPath, std::string & oText ) const
{
  oText.clear();
  std::vector<uint8_t> bytes;
  if ( !ReadBytes(iPath, bytes) )
    return false;

  oText.assign(reinterpret_cast<const char *>(bytes.data()), bytes.size());
  return true;
}

size_t Vfs::GetMountedPakCount() const
{
  std::lock_guard<std::mutex> lock(_Mutex);
  return _MountedPaks.size();
}

} // namespace RTRT::Assets
