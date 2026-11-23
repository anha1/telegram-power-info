#ifndef FILEUTILS_H
#define FILEUTILS_H

#include <LittleFS.h>

#include "Constants.h"

// Mounts LittleFS, formatting it when it can not be mounted (fresh device or
// the first boot after the SPIFFS firmware). Returns false if the file system
// is unusable.
bool initializeFileSystem();

#endif
