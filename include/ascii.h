#ifndef ASCII_H
#define ASCII_H

#include "cli.h"
#include "image.h"

#include <stdint.h>

typedef struct{
    uint8_t ch;
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t colorIndex;
} AsciiCell;

typedef struct{
    uint16_t width;
    uint16_t height;
    uint8_t bpp;
    uint16_t delayMs;
    AsciiCell *cells;
} AsciiFrame;

AppStatus asciiAllocFrame(uint16_t width, uint16_t height, uint8_t bpp, AsciiFrame *outFrame);
void asciiFreeFrame(AsciiFrame *frame);

uint8_t asciiRgbToXterm256(uint8_t r, uint8_t g, uint8_t b);
void asciiXterm256ToRgb(uint8_t index, uint8_t outRgb[3]);

AppStatus asciiConvertFrame(const RgbImage *scaledRgb, const CliConfig *config,
                            uint16_t delayMs, AsciiFrame *outFrame);

#endif