#include <RTRT/Assets/Vfs.h>

#include <iostream>
#include <string>

// ----------------------------------------------------------------------------
// RTRTPakBuilder
// Packs a source asset directory into a single .rtrtpak archive.
// Usage: RTRTPakBuilder <source_dir> <output.rtrtpak>
// ----------------------------------------------------------------------------
int main( int argc, char ** argv )
{
  if ( argc < 3 )
  {
    std::cerr << "Usage: RTRTPakBuilder <source_dir> <output.rtrtpak>" << std::endl;
    return 1;
  }

  const std::string sourceDir = argv[1];
  const std::string outPak    = argv[2];

  std::string error;
  if ( !RTRT::Assets::PakArchive::BuildFromDirectory(sourceDir, outPak, &error) )
  {
    std::cerr << "RTRTPakBuilder error: " << error << std::endl;
    return 1;
  }

  RTRT::Assets::PakArchive verify;
  if ( verify.Open(outPak, &error) )
  {
    std::cout << "RTRTPakBuilder: packed " << verify.ListEntries().size()
              << " file(s) into '" << outPak << "'." << std::endl;
  }
  else
  {
    std::cerr << "RTRTPakBuilder verification failed: " << error << std::endl;
    return 1;
  }

  return 0;
}
