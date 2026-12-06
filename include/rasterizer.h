#ifndef RASTERIZER_H
#define RASTERIZER_H

#include "ascii.h"
#include "image.h"

#include <stdint.h>

AppStatus rasterizeAllocCanvas(uint16_t gridW, uint16_t gridH, RgbImage *outCanvas);
AppStatus rasterizeFrameInto(const AsciiFrame *frame, const uint8_t bgRgb[3], RgbImage *canvas);
AppStatus rasterizeFrame(const AsciiFrame *frame, const uint8_t bgRgb[3], RgbImage *outCanvas);

#endif