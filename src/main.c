#include "asca_format.h"
#include "ascii.h"
#include "bmp_writer.h"
#include "cli.h"
#include "image.h"
#include "rasterizer.h"
#include "player.h"

#include <stdio.h>
#include <string.h>

static AppStatus convertStaticImage(const CliConfig *config){
    RgbImage src = {0};
    RgbImage scaled = {0};
    RgbImage canvas = {0};
    AsciiFrame frame = {0};
    AscaWriter writer = {0};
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

    status = asciiConvertFrame(&scaled, config, 0, &frame);
    if(status != APP_OK){
        goto cleanup;
    }

    if(config->outputFormat == FORMAT_ASCA){
        AscaHeader hdr = {0};
        hdr.version = ASCA_VERSION;
        hdr.flags = (config->bpp == 24) ? ASCA_FLAG_TRUECOLOR : 0u;
        hdr.width = frame.width;
        hdr.height = frame.height;
        hdr.fpsX100 = 0;
        memcpy(hdr.bgRgb, config->bgRgb, 3);
        hdr.fontHint = (config->charRatio <= 1.25f) ? ASCA_FONT_HINT_8X8 : ASCA_FONT_HINT_8X16;

        status = ascaWriterOpen(config->outputPath, &hdr, &writer);
        if(status != APP_OK){
            goto cleanup;
        }

        status = ascaWriterWriteFrame(&writer, &frame);
        if(status != APP_OK){
            goto cleanup;
        }

        status = ascaWriterFinish(&writer);
    }
    else if(config->outputFormat == FORMAT_BMP){
        status = rasterizeFrame(&frame, config->bgRgb, &canvas);
        if(status != APP_OK){
            goto cleanup;
        }

        status = bmpWriteRgbImage(config->outputPath, &canvas);
    }
    else{
        fprintf(stderr, "Error: Output format '%s' is not wired yet.\n",
                cliOutputFormatName(config->outputFormat));
        status = APP_ERR_CLI;
    }

cleanup:
    ascaWriterAbort(&writer);
    imageFreeRgb(&canvas);
    asciiFreeFrame(&frame);
    imageFreeRgb(&scaled);
    imageFreeRgb(&src);
    return status;
}

static AppStatus convertAscaToBmp(const CliConfig *config){
    AscaReader reader = {0};
    AsciiFrame frame = {0};
    RgbImage canvas = {0};
    AppStatus status = APP_OK;

    status = ascaReaderOpen(config->inputPath, &reader);
    if(status != APP_OK){
        goto cleanup;
    }

    uint32_t targetFrame = 0;
    if(reader.header.frameCount > 1u){
        if(!config->frameSet){
            fprintf(stderr, "Error: Animated .asca input (%u frames) requires --frame <index> for .bmp export.\n",
                    reader.header.frameCount);
            status = APP_ERR_CLI;
            goto cleanup;
        }
        targetFrame = config->frameIndex;
    }
    else if(config->frameSet && config->frameIndex != 0){
        fprintf(stderr, "Error: Frame index %u out of range for static .asca (1 frame).\n",
                config->frameIndex);
        status = APP_ERR_CLI;
        goto cleanup;
    }

    status = ascaReaderSeekFrame(&reader, targetFrame);
    if(status != APP_OK){
        goto cleanup;
    }

    status = ascaReaderReadFrame(&reader, &frame);
    if(status != APP_OK){
        goto cleanup;
    }

    status = rasterizeFrame(&frame, reader.header.bgRgb, &canvas);
    if(status != APP_OK){
        goto cleanup;
    }

    status = bmpWriteRgbImage(config->outputPath, &canvas);

cleanup:
    imageFreeRgb(&canvas);
    asciiFreeFrame(&frame);
    ascaReaderClose(&reader);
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

    if(config.mode == MODE_INSPECT){
        return (int)ascaInspectFile(config.inputPath);
    }

    if(config.mode == MODE_CONVERT){
        if(config.inputFormat == INPUT_IMAGE){
            return (int)convertStaticImage(&config);
        }
        if(config.inputFormat == INPUT_ASCA && config.outputFormat == FORMAT_BMP){
            return (int)convertAscaToBmp(&config);
        }
    }

    if(config.mode == MODE_DISPLAY){
        return (int)playerPlayAsca(config.inputPath,
                                   config.loopCount,
                                   config.fps,
                                   config.fpsSet,
                                   argc,
                                   argv);
    }

    fprintf(stderr, "Error: Requested pipeline mode is not wired yet.\n");
    return APP_ERR_CLI;
}