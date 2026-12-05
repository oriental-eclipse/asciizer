#include "cli.h"
#include "image.h"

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

static AppStatus runDay1ImageTest(const CliConfig *config){
    RgbImage src = {0};
    RgbImage scaled = {0};
    GrayImage gray = {0};
    SobelMap sobel = {0};
    AppStatus status = APP_OK;

    status = imageLoadStatic(config->inputPath, config->bgRgb, &src);
    if(status != APP_OK){
        goto cleanup;
    }

    uint16_t dstW = 0;
    uint16_t dstH = 0;
    status = imageComputeTargetSize(src.width, src.height, config, &dstW, &dstH);
    if(status != APP_OK){
        goto cleanup;
    }

    status = imageResizeArea(&src, dstW, dstH, &scaled);
    if(status != APP_OK){
        goto cleanup;
    }

    status = imageToGrayscale(&scaled, &gray);
    if(status != APP_OK){
        goto cleanup;
    }

    uint32_t totalCells = gray.width * gray.height;
    double sumLum = 0.0;
    for(uint32_t i = 0; i < totalCells; i++){
        sumLum += (double)gray.data[i];
    }

    uint32_t edgeCells = 0;
    if(config->edgeThreshold < 4.0f){
        status = imageComputeSobel(&gray, &sobel);
        if(status != APP_OK){
            goto cleanup;
        }

        float threshSq = config->edgeThreshold * config->edgeThreshold;
        for(uint32_t i = 0; i < totalCells; i++){
            float magSq = sobel.gx[i] * sobel.gx[i] + sobel.gy[i] * sobel.gy[i];
            if(magSq >= threshSq){
                edgeCells++;
            }
        }
    }

    printf("  loaded=%ux%u -> grid=%ux%u avgLum=%.3f edges=%u\n",
           src.width, src.height, scaled.width, scaled.height,
           sumLum / (double)totalCells, edgeCells);

cleanup:
    imageFreeSobel(&sobel);
    imageFreeGray(&gray);
    imageFreeRgb(&scaled);
    imageFreeRgb(&src);
    return status;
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

    if(config.mode == MODE_CONVERT && config.inputFormat == INPUT_IMAGE){
        status = runDay1ImageTest(&config);
        return (int)status;
    }

    return APP_OK;
}