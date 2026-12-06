#include "asca_format.h"
#include "ascii.h"
#include "bmp_writer.h"
#include "cli.h"
#include "gif_writer.h"
#include "image.h"
#include "media_io.h"
#include "player.h"
#include "rasterizer.h"

#include <stdio.h>
#include <string.h>

static AppStatus convertMediaToAsca(const CliConfig *config){
    MediaStream stream = {0};
    RgbImage rawFrame = {0};
    RgbImage scaled = {0};
    AsciiFrame asciiFrame = {0};
    AscaWriter writer = {0};
    AppStatus status = APP_OK;

    status = mediaStreamOpen(config, &stream);
    if(status != APP_OK){
        goto cleanup;
    }

    uint16_t dstW = 0;
    uint16_t dstH = 0;
    status = imageComputeTargetSize(stream.srcWidth, stream.srcHeight, config, &dstW, &dstH);
    if(status != APP_OK){
        goto cleanup;
    }

    AscaHeader hdr = {0};
    hdr.version = ASCA_VERSION;
    hdr.flags = (config->bpp == 24) ? ASCA_FLAG_TRUECOLOR : 0u;
    if(stream.isAnimated){
        hdr.flags |= ASCA_FLAG_ANIMATED;
    }
    hdr.width = dstW;
    hdr.height = dstH;
    hdr.fpsX100 = stream.isAnimated ? stream.fpsX100 : 0u;
    memcpy(hdr.bgRgb, config->bgRgb, 3u);
    hdr.fontHint = (config->charRatio <= 1.25f) ? ASCA_FONT_HINT_8X8 : ASCA_FONT_HINT_8X16;

    status = ascaWriterOpen(config->outputPath, &hdr, &writer);
    if(status != APP_OK){
        goto cleanup;
    }

    for(;;){
        uint16_t delayMs = 0;
        bool hasFrame = false;

        status = mediaStreamNextFrame(&stream, &rawFrame, &delayMs, &hasFrame);
        if(status != APP_OK || !hasFrame){
            break;
        }

        imageFreeRgb(&scaled);
        status = imageResizeArea(&rawFrame, dstW, dstH, &scaled);
        if(status != APP_OK){
            goto cleanup;
        }

        asciiFreeFrame(&asciiFrame);
        status = asciiConvertFrame(&scaled, config, delayMs, &asciiFrame);
        if(status != APP_OK){
            goto cleanup;
        }

        status = ascaWriterWriteFrame(&writer, &asciiFrame);
        if(status != APP_OK){
            goto cleanup;
        }
    }

    if(status == APP_OK){
        status = ascaWriterFinish(&writer);
    }

cleanup:
    ascaWriterAbort(&writer);
    asciiFreeFrame(&asciiFrame);
    imageFreeRgb(&scaled);
    imageFreeRgb(&rawFrame);
    mediaStreamClose(&stream);
    return status;
}

static AppStatus convertMediaToBmp(const CliConfig *config){
    MediaStream stream = {0};
    RgbImage rawFrame = {0};
    RgbImage scaled = {0};
    RgbImage canvas = {0};
    AsciiFrame asciiFrame = {0};
    AppStatus status = APP_OK;

    status = mediaStreamOpen(config, &stream);
    if(status != APP_OK){
        goto cleanup;
    }

    uint32_t targetIndex = 0;
    if(stream.isAnimated){
        if(!config->frameSet){
            fprintf(stderr, "Error: Animated input requires --frame <index> for .bmp export.\n");
            status = APP_ERR_CLI;
            goto cleanup;
        }
        targetIndex = config->frameIndex;
    }
    else if(config->frameSet && config->frameIndex != 0u){
        fprintf(stderr, "Error: Frame index %u out of range for static image (1 frame).\n",
                config->frameIndex);
        status = APP_ERR_CLI;
        goto cleanup;
    }

    uint32_t frameIdx = 0;
    bool found = false;

    for(;;){
        uint16_t delayMs = 0;
        bool hasFrame = false;

        status = mediaStreamNextFrame(&stream, &rawFrame, &delayMs, &hasFrame);
        if(status != APP_OK || !hasFrame){
            break;
        }

        if(frameIdx == targetIndex){
            found = true;
            break;
        }
        frameIdx++;
    }

    if(status != APP_OK){
        goto cleanup;
    }
    if(!found){
        fprintf(stderr, "Error: Frame index %u out of range (decoded %u frames).\n",
                targetIndex, frameIdx);
        status = APP_ERR_CLI;
        goto cleanup;
    }

    uint16_t dstW = 0;
    uint16_t dstH = 0;
    status = imageComputeTargetSize(stream.srcWidth, stream.srcHeight, config, &dstW, &dstH);
    if(status != APP_OK){
        goto cleanup;
    }

    status = imageResizeArea(&rawFrame, dstW, dstH, &scaled);
    if(status != APP_OK){
        goto cleanup;
    }

    status = asciiConvertFrame(&scaled, config, 0u, &asciiFrame);
    if(status != APP_OK){
        goto cleanup;
    }

    status = rasterizeFrame(&asciiFrame, config->bgRgb, &canvas);
    if(status != APP_OK){
        goto cleanup;
    }

    status = bmpWriteRgbImage(config->outputPath, &canvas);

cleanup:
    imageFreeRgb(&canvas);
    asciiFreeFrame(&asciiFrame);
    imageFreeRgb(&scaled);
    imageFreeRgb(&rawFrame);
    mediaStreamClose(&stream);
    return status;
}

static AppStatus convertMediaToGif(const CliConfig *config){
    MediaStream stream = {0};
    RgbImage rawFrame = {0};
    RgbImage scaled = {0};
    RgbImage canvas = {0};
    AsciiFrame asciiFrame = {0};
    GifAnimWriter gifWriter = {0};
    AppStatus status = APP_OK;

    status = mediaStreamOpen(config, &stream);
    if(status != APP_OK){
        goto cleanup;
    }

    uint16_t dstW = 0;
    uint16_t dstH = 0;
    status = imageComputeTargetSize(stream.srcWidth, stream.srcHeight, config, &dstW, &dstH);
    if(status != APP_OK){
        goto cleanup;
    }

    status = rasterizeAllocCanvas(dstW, dstH, &canvas);
    if(status != APP_OK){
        goto cleanup;
    }

    status = gifWriterOpen(config->outputPath, canvas.width, canvas.height,
                           config->bgRgb, &gifWriter);
    if(status != APP_OK){
        goto cleanup;
    }

    for(;;){
        uint16_t delayMs = 0;
        bool hasFrame = false;

        status = mediaStreamNextFrame(&stream, &rawFrame, &delayMs, &hasFrame);
        if(status != APP_OK || !hasFrame){
            break;
        }

        imageFreeRgb(&scaled);
        status = imageResizeArea(&rawFrame, dstW, dstH, &scaled);
        if(status != APP_OK){
            goto cleanup;
        }

        asciiFreeFrame(&asciiFrame);
        status = asciiConvertFrame(&scaled, config, delayMs, &asciiFrame);
        if(status != APP_OK){
            goto cleanup;
        }

        status = rasterizeFrameInto(&asciiFrame, config->bgRgb, &canvas);
        if(status != APP_OK){
            goto cleanup;
        }

        uint16_t effectiveDelay = (delayMs > 0u) ? delayMs : 100u;
        status = gifWriterWriteFrame(&gifWriter, &canvas, effectiveDelay);
        if(status != APP_OK){
            goto cleanup;
        }
    }

    if(status == APP_OK){
        status = gifWriterFinish(&gifWriter);
    }

cleanup:
    gifWriterAbort(&gifWriter);
    imageFreeRgb(&canvas);
    asciiFreeFrame(&asciiFrame);
    imageFreeRgb(&scaled);
    imageFreeRgb(&rawFrame);
    mediaStreamClose(&stream);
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
    else if(config->frameSet && config->frameIndex != 0u){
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

static AppStatus convertAscaToGif(const CliConfig *config){
    AscaReader reader = {0};
    AsciiFrame frame = {0};
    RgbImage canvas = {0};
    GifAnimWriter gifWriter = {0};
    AppStatus status = APP_OK;

    status = ascaReaderOpen(config->inputPath, &reader);
    if(status != APP_OK){
        goto cleanup;
    }

    const AscaHeader *hdr = &reader.header;

    status = rasterizeAllocCanvas(hdr->width, hdr->height, &canvas);
    if(status != APP_OK){
        goto cleanup;
    }

    status = gifWriterOpen(config->outputPath, canvas.width, canvas.height,
                           hdr->bgRgb, &gifWriter);
    if(status != APP_OK){
        goto cleanup;
    }

    for(uint32_t i = 0; i < hdr->frameCount; i++){
        asciiFreeFrame(&frame);
        status = ascaReaderReadFrame(&reader, &frame);
        if(status != APP_OK){
            goto cleanup;
        }

        status = rasterizeFrameInto(&frame, hdr->bgRgb, &canvas);
        if(status != APP_OK){
            goto cleanup;
        }

        uint16_t delayMs = ascaResolveFrameDelayMs(hdr, frame.delayMs);
        if(delayMs == 0u){
            delayMs = 100u;
        }

        status = gifWriterWriteFrame(&gifWriter, &canvas, delayMs);
        if(status != APP_OK){
            goto cleanup;
        }
    }

    status = gifWriterFinish(&gifWriter);

cleanup:
    gifWriterAbort(&gifWriter);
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

    if(config.mode == MODE_DISPLAY){
        return (int)playerPlayAsca(config.inputPath,
                                   config.loopCount,
                                   config.fps,
                                   config.fpsSet,
                                   argc,
                                   argv);
    }

    if(config.mode == MODE_CONVERT){
        if(config.inputFormat == INPUT_ASCA){
            if(config.outputFormat == FORMAT_BMP){
                return (int)convertAscaToBmp(&config);
            }
            if(config.outputFormat == FORMAT_GIF){
                return (int)convertAscaToGif(&config);
            }
            fprintf(stderr, "Error: Cannot convert .asca to .asca; choose .bmp or .gif output.\n");
            return APP_ERR_CLI;
        }

        if(config.outputFormat == FORMAT_ASCA){
            return (int)convertMediaToAsca(&config);
        }
        if(config.outputFormat == FORMAT_BMP){
            return (int)convertMediaToBmp(&config);
        }
        if(config.outputFormat == FORMAT_GIF){
            return (int)convertMediaToGif(&config);
        }
    }

    fprintf(stderr, "Error: Unsupported command mode.\n");
    return APP_ERR_CLI;
}