#ifndef GIF_WRITER_H
#define GIF_WRITER_H

#include "cli.h"
#include "image.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef struct{
    FILE *fp;
    uint16_t width;
    uint16_t height;
    uint8_t bgRgb[3];
    uint8_t *currIdx;
    uint8_t *prevIdx;
    uint32_t framesWritten;
    bool hasPrev;
} GifAnimWriter;

AppStatus gifWriterOpen(const char *path, uint32_t width, uint32_t height,
                        const uint8_t bgRgb[3], GifAnimWriter *outWriter);
AppStatus gifWriterWriteFrame(GifAnimWriter *writer, const RgbImage *canvas, uint16_t delayMs);
AppStatus gifWriterFinish(GifAnimWriter *writer);
void gifWriterAbort(GifAnimWriter *writer);

#endif