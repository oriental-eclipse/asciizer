#include "asca_format.h"
#include "ascii.h"
#include "cli.h"
#include "image.h"

#include <stdio.h>
#include <string.h>

static AppStatus convertStaticImageToAsca(const CliConfig *config){
    RgbImage src = {0};
    RgbImage scaled = {0};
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

cleanup:
    ascaWriterAbort(&writer);
    asciiFreeFrame(&frame);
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

    if(config.mode == MODE_INSPECT){
        return (int)ascaInspectFile(config.inputPath);
    }

    if(config.mode == MODE_CONVERT &&
       config.inputFormat == INPUT_IMAGE &&
       config.outputFormat == FORMAT_ASCA){
        return (int)convertStaticImageToAsca(&config);
    }

    fprintf(stderr, "Error: Requested pipeline mode is not wired yet.\n");
    return APP_ERR_CLI;
}