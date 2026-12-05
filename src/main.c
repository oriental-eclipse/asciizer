#include "cli.h"

#include <stdio.h>

static void printConfigSummary(const CliConfig *config){
    if(config->mode == MODE_CONVERT){
        printf("[CONVERT] %s -> %s (format=%s)\n",
               config->inputPath, config->outputPath,
               cliOutputFormatName(config->outputFormat));

        if(config->scaleSet){
            printf("  scale=%.3f", config->scale);
        }
        else{
            printf("  width=%u height=%u", config->width, config->height);
        }

        printf(" bpp=%u fps=%.1f edge=%.2f ratio=%.2f bg=#%02X%02X%02X\n",
               config->bpp, config->fps, config->edgeThreshold, config->charRatio,
               config->bgRgb[0], config->bgRgb[1], config->bgRgb[2]);
    }
    else if(config->mode == MODE_DISPLAY){
        printf("[DISPLAY] %s (loop=%d, fps=%.1f, fpsOverride=%s)\n",
               config->inputPath, config->loopCount, config->fps,
               config->fpsSet ? "yes" : "no");
    }
    else if(config->mode == MODE_INSPECT){
        printf("[INSPECT] %s\n", config->inputPath);
    }
}

int main(int argc, char *argv[]){
    CliConfig config;
    AppStatus status = cliParseArgs(argc, argv, &config);

    if(status != APP_OK){
        fprintf(stderr, "Run '%s --help' for usage.\n",
                (argc > 0 && argv[0]) ? argv[0] : "asciizer");
        return (int)status;
    }

    if(config.mode == MODE_HELP){
        cliPrintUsage((argc > 0) ? argv[0] : "asciizer");
        return APP_OK;
    }

    printConfigSummary(&config);
    return APP_OK;
}