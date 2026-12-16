#ifndef MCPSP_PLATFORM_ASSET_PAK_H
#define MCPSP_PLATFORM_ASSET_PAK_H

#include <cstddef>
#include <string>
#include <vector>

// Mounted assets.pak (MCPK v1, same layout as OptiCraft Heritage).
//
// Keys are the paths relative to the packed data/ directory, for example
// "images/terrain.png" or "sound/music.bin". Lookups are case-insensitive.
// The reader keeps only the table and names in RAM; file contents are read
// through a file descriptor at the entry's dataOffset, so large files such as
// sound/music.bin are streamed rather than loaded whole.
namespace AssetPak {

bool mountFrom(const char* baseDir);
bool mountFile(const char* path);
bool mounted();
const char* archivePath();
unsigned int entryCount();

// Maps a path used by the game (assetPath output, "data/...", "pak://...")
// to a pak key. Returns false when the path is not under the asset root.
bool resolvePathToKey(const char* path, char* keyOut, size_t keyCap);

bool findEntry(const char* key, unsigned int* dataOffset, unsigned int* size);
bool readEntry(const char* key, unsigned int offset, void* dst, unsigned int length);

// Opens the pak and returns a new read-only descriptor positioned nowhere
// (callers seek to dataOffset + offset). Returns -1 when the key is missing.
int openReadFd(const char* key, unsigned int* dataOffset, unsigned int* size);

bool listChildren(const char* directoryKey, std::vector<std::string>& out);
bool isDirectory(const char* key);

} // namespace AssetPak

#endif // MCPSP_PLATFORM_ASSET_PAK_H
