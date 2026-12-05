#include "cli.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void cliInitDefaults(CliConfig *config){
    if(!config){
        return;
    }

    memset(config, 0, sizeof(*config));

    config->mode = MODE_NONE;
    config->inputFormat = INPUT_UNKNOWN;
    config->outputFormat = FORMAT_AUTO;
    config->width = DEFAULT_WIDTH;
    config->fps = DEFAULT_FPS;
    config->bpp = DEFAULT_BPP;
    config->edgeThreshold = DEFAULT_EDGE_THRESHOLD;
    config->charRatio = DEFAULT_CHAR_RATIO;
    config->charset = DEFAULT_CHARSET;
    config->loopCount = DEFAULT_LOOP_COUNT;
}