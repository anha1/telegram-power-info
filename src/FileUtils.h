#ifndef FILEUTILS_H
#define FILEUTILS_H

#include <LittleFS.h>

#include "Constants.h"

// Mounts LittleFS, formatting it when it can not be mounted (fresh device or
// the first boot after the SPIFFS firmware). Returns false if the file system
// is unusable.
bool initializeFileSystem();

// Replaces the file at `path` with `size` bytes from `data`: writes a temporary
// file and renames it over the old one, so a power loss leaves either the old
// or the new content, never a mix.
bool writeFileAtomic(const char* path, const void* data, size_t size);

#endif
