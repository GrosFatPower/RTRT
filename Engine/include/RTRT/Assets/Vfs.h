#ifndef _RTRT_Assets_Vfs_
#define _RTRT_Assets_Vfs_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace RTRT::Assets
{

// ----------------------------------------------------------------------------
// PakEntry
// Metadata descriptor for a single file packed inside an .rtrtpak archive.
// ----------------------------------------------------------------------------
struct PakEntry
{
  std::string _Path;
  uint64_t    _Offset = 0u;
  uint64_t    _Size   = 0u;
  uint64_t    _Hash   = 0u;
};

// ----------------------------------------------------------------------------
// PakArchive
// Read-only memory-offset reader and static builder for .rtrtpak archives.
// Format (little-endian):
//   Header: "RTRTPK01" (8B), uint32 version (1), uint32 entryCount,
//           uint64 tocOffset
//   Data:   Concatenated raw file payloads
//   TOC:    [uint32 pathLen, char[pathLen], uint64 offset, uint64 size,
//            uint64 fnv1a64Hash] * entryCount
// ----------------------------------------------------------------------------
class PakArchive
{
public:
  static constexpr char     kMagic[8] = { 'R', 'T', 'R', 'T', 'P', 'K', '0', '1' };
  static constexpr uint32_t kVersion  = 1u;

  PakArchive();
  ~PakArchive();

  PakArchive( const PakArchive & ) = delete;
  PakArchive & operator=( const PakArchive & ) = delete;
  PakArchive( PakArchive && iOther ) noexcept;
  PakArchive & operator=( PakArchive && iOther ) noexcept;

  bool Open( const std::string & iPakPath, std::string * oError = nullptr );
  void Close();
  bool IsOpen() const;

  const std::string & GetArchivePath() const { return _ArchivePath; }

  bool Exists( const std::string & iVirtualPath ) const;
  bool ReadBytes( const std::string & iVirtualPath, std::vector<uint8_t> & oData ) const;

  const std::vector<PakEntry> & ListEntries() const { return _Entries; }

  static bool BuildFromDirectory( const std::string & iSourceDir,
                                  const std::string & iOutPakPath,
                                  std::string *       oError = nullptr );

  static bool BuildFromFiles( const std::vector<std::pair<std::string, std::string>> & iVirtualToDiskPaths,
                              const std::string &                                      iOutPakPath,
                              std::string *                                            oError = nullptr );

private:
  std::string                           _ArchivePath;
  std::vector<PakEntry>                 _Entries;
  std::unordered_map<std::string, size_t> _Lookup;
  bool                                  _IsOpen = false;
};

// ----------------------------------------------------------------------------
// Vfs
// Thread-safe virtual filesystem serving mounted .rtrtpak archives with
// optional loose-file fallback (enabled in dev, disabled in RTRT_SHIPPING).
// Later-mounted archives override earlier ones.
// ----------------------------------------------------------------------------
class Vfs
{
public:
  static Vfs & Get();

  static std::string NormalizePath( const std::string & iPath );

  bool MountPak( const std::string & iPakPath, std::string * oError = nullptr );
  void UnmountAll();

  void SetAllowLooseFiles( bool iAllow );
  bool GetAllowLooseFiles() const;

  bool Exists( const std::string & iPath ) const;
  bool ReadBytes( const std::string & iPath, std::vector<uint8_t> & oData ) const;
  bool ReadText( const std::string & iPath, std::string & oText ) const;

  size_t GetMountedPakCount() const;

private:
  Vfs();

  mutable std::mutex                      _Mutex;
  std::vector<std::unique_ptr<PakArchive>> _MountedPaks;
  bool                                    _AllowLooseFiles = true;
};

} // namespace RTRT::Assets

#endif /* _RTRT_Assets_Vfs_ */
