#ifndef MEDIA_IO_H
#define MEDIA_IO_H

#include "cli.h"
#include "image.h"
#include "platform.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct{
    InputFormat kind;
    uint32_t srcWidth;
    uint32_t srcHeight;
    uint8_t bgRgb[3];
    bool isAnimated;
    uint16_t fpsX100;

    /* Static image state */
    RgbImage staticFrame;
    bool staticEmitted;

    /* Animated GIF state (stbi_load_gif_from_memory) */
    uint8_t *gifRgbaFrames;
    int *gifDelaysMs;
    uint32_t gifFrameCount;
    uint32_t gifNextIndex;
    bool gifResampleFps;
    double gifTotalDurationMs;
    double gifStepMs;
    double gifSampleTimeMs;
    uint16_t gifResampleDelayMs;

    /* MP4 streaming state (ffmpeg raw RGB24 pipe) */
    PlatformProc *ffmpegProc;
    size_t mp4FrameBytes;
    uint16_t mp4DelayMs;
    uint32_t mp4FramesRead;
} MediaStream;

AppStatus mediaStreamOpen(const CliConfig *config, MediaStream *outStream);
AppStatus mediaStreamNextFrame(MediaStream *stream, RgbImage *ioFrame,
                               uint16_t *outDelayMs, bool *outHasFrame);
void mediaStreamClose(MediaStream *stream);

#endif