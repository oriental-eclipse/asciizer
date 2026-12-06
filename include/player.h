#ifndef PLAYER_H
#define PLAYER_H

#include "cli.h"

#include <stdbool.h>

AppStatus playerPlayAsca(const char *path, int loopCount, float overrideFps, bool hasOverrideFps, int argc, char *const argv[]);

#endif