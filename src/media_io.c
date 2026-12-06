#include "media_io.h"
#include "stb_image.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t blendChannel(uint8_t src, uint8_t bg, uint8_t alpha){
    uint32_t blended = ((uint32_t)src * alpha) +
                       ((uint32_t)bg * (255u - alpha)) +
                       127u;
    return (uint8_t)(blended / 255u);
}

static AppStatus ensureRgbBuffer(uint32_t width, uint32_t height, RgbImage *ioFrame){
    if(ioFrame->data && ioFrame->width == width && ioFrame->height == height){
        return APP_OK;
    }

    imageFreeRgb(ioFrame);
    return imageAllocRgb(width, height, ioFrame);
}

static uint16_t fpsToDelayMs(float fps){
    double ms = (1000.0 / (double)fps) + 0.5;
    if(ms < 1.0){
        return 1u;
    }
    if(ms > (double)UINT16_MAX){
        return UINT16_MAX;
    }
    return (uint16_t)ms;
}

static uint16_t fpsToX100(float fps){
    double scaled = (double)fps * 100.0 + 0.5;
    if(scaled < 1.0){
        return 1u;
    }
    if(scaled > (double)UINT16_MAX){
        return UINT16_MAX;
    }
    return (uint16_t)scaled;
}

static uint16_t normalizeGifDelayMs(int rawDelay){
    if(rawDelay <= 0){
        return 100u;
    }
    if(rawDelay > (int)UINT16_MAX){
        return UINT16_MAX;
    }
    return (uint16_t)rawDelay;
}

static AppStatus readEntireFile(const char *path, uint8_t **outBuf, size_t *outSize){
    *outBuf = NULL;
    *outSize = 0;

    FILE *fp = fopen(path, "rb");
    if(!fp){
        fprintf(stderr, "Error: Failed to open '%s' for reading.\n", path);
        return APP_ERR_IO;
    }

    AppStatus status = APP_OK;
    uint8_t *buf = NULL;

    if(fseek(fp, 0, SEEK_END) != 0){
        fprintf(stderr, "Error: Failed to seek end of '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    long rawSize = ftell(fp);
    if(rawSize <= 0 || (uint64_t)rawSize > (uint64_t)INT_MAX){
        fprintf(stderr, "Error: Invalid or oversized GIF file '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    if(fseek(fp, 0, SEEK_SET) != 0){
        fprintf(stderr, "Error: Failed to rewind '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    size_t fileSize = (size_t)rawSize;
    buf = (uint8_t *)malloc(fileSize);
    if(!buf){
        fprintf(stderr, "Error: Failed to allocate buffer for '%s'.\n", path);
        status = APP_ERR_MEM;
        goto cleanup;
    }

    if(fread(buf, 1u, fileSize, fp) != fileSize){
        fprintf(stderr, "Error: Failed to read '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    *outBuf = buf;
    *outSize = fileSize;
    buf = NULL;

cleanup:
    free(buf);
    fclose(fp);
    return status;
}

static bool parseVideoResolution(const char *stderrText, uint32_t *outW, uint32_t *outH){
    const char *line = stderrText;

    while(line && *line != '\0'){
        const char *lineEnd = strchr(line, '\n');
        size_t lineLen = lineEnd ? (size_t)(lineEnd - line) : strlen(line);

        const char *streamTag = strstr(line, "Stream #");
        const char *videoTag = strstr(line, "Video:");

        if(streamTag && videoTag &&
           (size_t)(streamTag - line) < lineLen &&
           (size_t)(videoTag - line) < lineLen){
            const char *p = videoTag + 6;
            const char *limit = line + lineLen;

            while(p < limit){
                if((p == videoTag + 6 || p[-1] == ' ' || p[-1] == ',') &&
                   *p >= '1' && *p <= '9'){
                    uint32_t w = 0;
                    const char *q = p;
                    while(q < limit && isdigit((unsigned char)*q) && w < 100000u){
                        w = w * 10u + (uint32_t)(*q - '0');
                        q++;
                    }

                    if(q < limit && *q == 'x' && (q + 1) < limit &&
                       q[1] >= '1' && q[1] <= '9'){
                        q++;
                        uint32_t h = 0;
                        while(q < limit && isdigit((unsigned char)*q) && h < 100000u){
                            h = h * 10u + (uint32_t)(*q - '0');
                            q++;
                        }

                        bool validEnd = (q == limit || *q == ',' || *q == ' ' ||
                                         *q == '\r' || *q == '[');
                        if(validEnd && w >= 1u && w <= 16384u && h >= 1u && h <= 16384u){
                            *outW = w;
                            *outH = h;
                            return true;
                        }
                    }
                }
                p++;
            }
        }

        if(!lineEnd){
            break;
        }
        line = lineEnd + 1;
    }

    return false;
}

static AppStatus probeMp4Dimensions(const char *ffmpegPath, const char *inputPath,
                                    uint32_t *outW, uint32_t *outH){
    const char *probeArgv[] = {
        ffmpegPath,
        "-hide_banner",
        "-i", inputPath,
        NULL
    };

    PlatformProc *proc = platformProcSpawn(probeArgv, PLATFORM_PIPE_STDERR);
    if(!proc){
        fprintf(stderr, "Error: Failed to launch ffmpeg ('%s') for .mp4 input.\n", ffmpegPath);
        fprintf(stderr, "Place ffmpeg beside the asciizer executable or add it to system PATH.\n");
        return (AppStatus)4;
    }

    size_t cap = 65536u;
    char *stderrBuf = (char *)malloc(cap);
    if(!stderrBuf){
        (void)platformProcClose(proc, NULL);
        fprintf(stderr, "Error: Failed to allocate ffmpeg probe buffer.\n");
        return APP_ERR_MEM;
    }

    size_t used = 0;
    for(;;){
        if(used + 1u >= cap){
            uint8_t sink[1024];
            ptrdiff_t skipped = platformProcRead(proc, sink, sizeof(sink));
            if(skipped <= 0){
                break;
            }
            continue;
        }

        ptrdiff_t n = platformProcRead(proc, (uint8_t *)(stderrBuf + used), cap - 1u - used);
        if(n <= 0){
            break;
        }
        used += (size_t)n;
    }
    stderrBuf[used] = '\0';

    int exitCode = -1;
    (void)platformProcClose(proc, &exitCode);

    if(exitCode == 127 || used == 0){
        free(stderrBuf);
        fprintf(stderr, "Error: ffmpeg executable ('%s') could not be executed.\n", ffmpegPath);
        fprintf(stderr, "Place ffmpeg beside the asciizer executable or install it on system PATH.\n");
        return (AppStatus)4;
    }

    bool found = parseVideoResolution(stderrBuf, outW, outH);
    free(stderrBuf);

    if(!found){
        fprintf(stderr, "Error: Could not detect a valid video stream resolution in '%s'.\n",
                inputPath);
        return (AppStatus)4;
    }

    return APP_OK;
}

static AppStatus openStaticStream(const CliConfig *config, MediaStream *stream){
    AppStatus status = imageLoadStatic(config->inputPath, config->bgRgb, &stream->staticFrame);
    if(status != APP_OK){
        return status;
    }

    stream->srcWidth = stream->staticFrame.width;
    stream->srcHeight = stream->staticFrame.height;
    stream->isAnimated = false;
    stream->fpsX100 = 0u;
    return APP_OK;
}

static AppStatus openGifStream(const CliConfig *config, MediaStream *stream){
    uint8_t *fileBuf = NULL;
    size_t fileSize = 0;
    AppStatus status = readEntireFile(config->inputPath, &fileBuf, &fileSize);
    if(status != APP_OK){
        return status;
    }

    int *delays = NULL;
    int w = 0;
    int h = 0;
    int z = 0;
    int comp = 0;

    unsigned char *rgba = stbi_load_gif_from_memory(fileBuf, (int)fileSize,
                                                    &delays, &w, &h, &z, &comp, 4);
    free(fileBuf);

    if(!rgba){
        free(delays);
        fprintf(stderr, "Error: Failed to decode GIF '%s': %s\n",
                config->inputPath, stbi_failure_reason());
        return APP_ERR_IO;
    }

    if(w <= 0 || h <= 0 || z <= 0){
        stbi_image_free(rgba);
        free(delays);
        fprintf(stderr, "Error: Invalid GIF geometry in '%s' (%dx%d, %d frames).\n",
                config->inputPath, w, h, z);
        return APP_ERR_IO;
    }

    stream->srcWidth = (uint32_t)w;
    stream->srcHeight = (uint32_t)h;
    stream->gifRgbaFrames = rgba;
    stream->gifDelaysMs = delays;
    stream->gifFrameCount = (uint32_t)z;
    stream->gifNextIndex = 0;

    if(z == 1){
        stream->isAnimated = false;
        stream->fpsX100 = 0u;
        return APP_OK;
    }

    stream->isAnimated = true;

    double totalMs = 0.0;
    for(uint32_t i = 0; i < stream->gifFrameCount; i++){
        uint16_t d = delays ? normalizeGifDelayMs(delays[i]) : 100u;
        totalMs += (double)d;
    }
    if(totalMs < 1.0){
        totalMs = (double)stream->gifFrameCount * 100.0;
    }
    stream->gifTotalDurationMs = totalMs;

    if(config->fpsSet){
        stream->gifResampleFps = true;
        stream->gifStepMs = 1000.0 / (double)config->fps;
        stream->gifSampleTimeMs = 0.0;
        stream->gifResampleDelayMs = fpsToDelayMs(config->fps);
        stream->fpsX100 = fpsToX100(config->fps);
    }
    else{
        stream->gifResampleFps = false;
        double avgFps = ((double)stream->gifFrameCount * 1000.0) / totalMs;
        if(avgFps < 0.1){
            avgFps = 0.1;
        }
        if(avgFps > 655.0){
            avgFps = 655.0;
        }
        stream->fpsX100 = fpsToX100((float)avgFps);
    }

    return APP_OK;
}

static AppStatus openMp4Stream(const CliConfig *config, MediaStream *stream){
    char ffmpegPath[4128];
    if(!platformFindFfmpeg(ffmpegPath, sizeof(ffmpegPath))){
        fprintf(stderr, "Error: Failed to resolve ffmpeg executable path.\n");
        return (AppStatus)4;
    }

    uint32_t srcW = 0;
    uint32_t srcH = 0;
    AppStatus status = probeMp4Dimensions(ffmpegPath, config->inputPath, &srcW, &srcH);
    if(status != APP_OK){
        return status;
    }

    uint64_t frameBytes64 = (uint64_t)srcW * (uint64_t)srcH * 3u;
    if(frameBytes64 == 0 || frameBytes64 > (uint64_t)SIZE_MAX){
        fprintf(stderr, "Error: Video frame buffer %ux%u overflows memory bounds.\n", srcW, srcH);
        return APP_ERR_MEM;
    }

    char vfFilter[64];
    snprintf(vfFilter, sizeof(vfFilter), "fps=%.4f", (double)config->fps);

    const char *decodeArgv[] = {
        ffmpegPath,
        "-v", "error",
        "-i", config->inputPath,
        "-vf", vfFilter,
        "-f", "rawvideo",
        "-pix_fmt", "rgb24",
        "pipe:1",
        NULL
    };

    PlatformProc *proc = platformProcSpawn(decodeArgv, PLATFORM_PIPE_STDOUT);
    if(!proc){
        fprintf(stderr, "Error: Failed to start ffmpeg decoder pipe for '%s'.\n",
                config->inputPath);
        return (AppStatus)4;
    }

    stream->srcWidth = srcW;
    stream->srcHeight = srcH;
    stream->isAnimated = true;
    stream->fpsX100 = fpsToX100(config->fps);
    stream->ffmpegProc = proc;
    stream->mp4FrameBytes = (size_t)frameBytes64;
    stream->mp4DelayMs = fpsToDelayMs(config->fps);
    stream->mp4FramesRead = 0;
    return APP_OK;
}

AppStatus mediaStreamOpen(const CliConfig *config, MediaStream *outStream){
    if(!config || !config->inputPath || !outStream){
        return APP_ERR_CLI;
    }

    memset(outStream, 0, sizeof(*outStream));
    outStream->kind = config->inputFormat;
    memcpy(outStream->bgRgb, config->bgRgb, 3u);

    if(config->inputFormat == INPUT_IMAGE){
        return openStaticStream(config, outStream);
    }
    if(config->inputFormat == INPUT_GIF){
        return openGifStream(config, outStream);
    }
    if(config->inputFormat == INPUT_MP4){
        return openMp4Stream(config, outStream);
    }

    fprintf(stderr, "Error: Unsupported media input format for streaming.\n");
    return APP_ERR_CLI;
}

static void compositeRgbaIntoRgb(const uint8_t *rgba, uint32_t width, uint32_t height,
                                 const uint8_t bgRgb[3], uint8_t *dstRgb){
    size_t totalPixels = (size_t)width * (size_t)height;

    for(size_t i = 0; i < totalPixels; i++){
        uint8_t r = rgba[i * 4u + 0u];
        uint8_t g = rgba[i * 4u + 1u];
        uint8_t b = rgba[i * 4u + 2u];
        uint8_t a = rgba[i * 4u + 3u];

        if(a == 255u){
            dstRgb[i * 3u + 0u] = r;
            dstRgb[i * 3u + 1u] = g;
            dstRgb[i * 3u + 2u] = b;
        }
        else if(a == 0u){
            dstRgb[i * 3u + 0u] = bgRgb[0];
            dstRgb[i * 3u + 1u] = bgRgb[1];
            dstRgb[i * 3u + 2u] = bgRgb[2];
        }
        else{
            dstRgb[i * 3u + 0u] = blendChannel(r, bgRgb[0], a);
            dstRgb[i * 3u + 1u] = blendChannel(g, bgRgb[1], a);
            dstRgb[i * 3u + 2u] = blendChannel(b, bgRgb[2], a);
        }
    }
}

static uint32_t findGifFrameAtTime(const MediaStream *stream, double timeMs){
    double accum = 0.0;
    for(uint32_t i = 0; i < stream->gifFrameCount; i++){
        uint16_t d = stream->gifDelaysMs ? normalizeGifDelayMs(stream->gifDelaysMs[i]) : 100u;
        accum += (double)d;
        if(timeMs < accum){
            return i;
        }
    }
    return stream->gifFrameCount - 1u;
}

AppStatus mediaStreamNextFrame(MediaStream *stream, RgbImage *ioFrame,
                               uint16_t *outDelayMs, bool *outHasFrame){
    if(!stream || !ioFrame || !outDelayMs || !outHasFrame){
        return APP_ERR_CLI;
    }

    *outHasFrame = false;
    *outDelayMs = 0u;

    if(stream->kind == INPUT_IMAGE){
        if(stream->staticEmitted){
            return APP_OK;
        }

        AppStatus status = ensureRgbBuffer(stream->srcWidth, stream->srcHeight, ioFrame);
        if(status != APP_OK){
            return status;
        }

        size_t bytes = (size_t)stream->srcWidth * (size_t)stream->srcHeight * 3u;
        memcpy(ioFrame->data, stream->staticFrame.data, bytes);
        stream->staticEmitted = true;
        *outDelayMs = 0u;
        *outHasFrame = true;
        return APP_OK;
    }

    if(stream->kind == INPUT_GIF){
        uint32_t srcIndex = 0;
        uint16_t delayMs = 0;

        if(!stream->gifResampleFps){
            if(stream->gifNextIndex >= stream->gifFrameCount){
                return APP_OK;
            }
            srcIndex = stream->gifNextIndex++;
            if(stream->isAnimated){
                delayMs = stream->gifDelaysMs
                              ? normalizeGifDelayMs(stream->gifDelaysMs[srcIndex])
                              : 100u;
            }
        }
        else{
            if(stream->gifSampleTimeMs >= stream->gifTotalDurationMs){
                return APP_OK;
            }
            srcIndex = findGifFrameAtTime(stream, stream->gifSampleTimeMs);
            stream->gifSampleTimeMs += stream->gifStepMs;
            delayMs = stream->gifResampleDelayMs;
        }

        AppStatus status = ensureRgbBuffer(stream->srcWidth, stream->srcHeight, ioFrame);
        if(status != APP_OK){
            return status;
        }

        size_t frameRgbaBytes = (size_t)stream->srcWidth * (size_t)stream->srcHeight * 4u;
        const uint8_t *rgba = stream->gifRgbaFrames + (size_t)srcIndex * frameRgbaBytes;
        compositeRgbaIntoRgb(rgba, stream->srcWidth, stream->srcHeight,
                             stream->bgRgb, ioFrame->data);

        *outDelayMs = delayMs;
        *outHasFrame = true;
        return APP_OK;
    }

    if(stream->kind == INPUT_MP4){
        if(!stream->ffmpegProc){
            return APP_OK;
        }

        AppStatus status = ensureRgbBuffer(stream->srcWidth, stream->srcHeight, ioFrame);
        if(status != APP_OK){
            return status;
        }

        size_t totalRead = 0;
        while(totalRead < stream->mp4FrameBytes){
            ptrdiff_t n = platformProcRead(stream->ffmpegProc,
                                           ioFrame->data + totalRead,
                                           stream->mp4FrameBytes - totalRead);
            if(n < 0){
                fprintf(stderr, "Error: Failed reading decoded video frame from ffmpeg pipe.\n");
                return (AppStatus)4;
            }
            if(n == 0){
                break;
            }
            totalRead += (size_t)n;
        }

        if(totalRead == 0){
            int exitCode = 0;
            (void)platformProcClose(stream->ffmpegProc, &exitCode);
            stream->ffmpegProc = NULL;

            if(exitCode != 0 && stream->mp4FramesRead == 0){
                fprintf(stderr, "Error: ffmpeg exited with code %d before decoding any frames.\n",
                        exitCode);
                return (AppStatus)4;
            }
            return APP_OK;
        }

        if(totalRead < stream->mp4FrameBytes){
            int exitCode = 0;
            (void)platformProcClose(stream->ffmpegProc, &exitCode);
            stream->ffmpegProc = NULL;
            fprintf(stderr, "Error: Truncated RGB24 frame from ffmpeg pipe.\n");
            return (AppStatus)4;
        }

        stream->mp4FramesRead++;
        *outDelayMs = stream->mp4DelayMs;
        *outHasFrame = true;
        return APP_OK;
    }

    return APP_ERR_CLI;
}

void mediaStreamClose(MediaStream *stream){
    if(!stream){
        return;
    }

    imageFreeRgb(&stream->staticFrame);

    if(stream->gifRgbaFrames){
        stbi_image_free(stream->gifRgbaFrames);
        stream->gifRgbaFrames = NULL;
    }
    free(stream->gifDelaysMs);
    stream->gifDelaysMs = NULL;

    if(stream->ffmpegProc){
        (void)platformProcClose(stream->ffmpegProc, NULL);
        stream->ffmpegProc = NULL;
    }

    memset(stream, 0, sizeof(*stream));
}