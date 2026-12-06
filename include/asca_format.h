#ifndef ASCA_FORMAT_H
#define ASCA_FORMAT_H

#include "ascii.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define ASCA_HEADER_SIZE         24u
#define ASCA_FRAME_HEADER_SIZE   4u
#define ASCA_PALETTE_SIZE        768u
#define ASCA_VERSION             1u

#define ASCA_FLAG_ANIMATED       0x01u
#define ASCA_FLAG_TRUECOLOR      0x02u
#define ASCA_FLAG_CUSTOM_PALETTE 0x04u

#define ASCA_FONT_HINT_8X16      0u
#define ASCA_FONT_HINT_8X8       1u

typedef struct{
    uint8_t version;
    uint8_t flags;
    uint16_t width;
    uint16_t height;
    uint32_t frameCount;
    uint16_t fpsX100;
    uint8_t bgRgb[3];
    uint8_t fontHint;
    uint8_t reserved[4];
} AscaHeader;

typedef struct{
    FILE *fp;
    AscaHeader header;
    uint32_t framesWritten;
    uint8_t *ioBuf;
    size_t ioBufSize;
} AscaWriter;

typedef struct{
    FILE *fp;
    AscaHeader header;
    uint8_t customPalette[ASCA_PALETTE_SIZE];
    bool hasCustomPalette;
    uint64_t dataOffset;
    uint64_t frameStride;
    uint32_t currentFrame;
    uint8_t *ioBuf;
    size_t ioBufSize;
} AscaReader;

bool ascaHeaderIsAnimated(const AscaHeader *header);
uint8_t ascaHeaderBpp(const AscaHeader *header);
uint16_t ascaResolveFrameDelayMs(const AscaHeader *header, uint16_t frameDelayMs);

AppStatus ascaWriterOpen(const char *path, const AscaHeader *header, AscaWriter *outWriter);
AppStatus ascaWriterWriteFrame(AscaWriter *writer, const AsciiFrame *frame);
AppStatus ascaWriterFinish(AscaWriter *writer);
void ascaWriterAbort(AscaWriter *writer);

AppStatus ascaReaderOpen(const char *path, AscaReader *outReader);
AppStatus ascaReaderReadFrame(AscaReader *reader, AsciiFrame *outFrame);
AppStatus ascaReaderSeekFrame(AscaReader *reader, uint32_t frameIndex);
void ascaReaderClose(AscaReader *reader);

AppStatus ascaInspectFile(const char *path);

#endif