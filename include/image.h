#ifndef IMAGE_H
#define IMAGE_H

#include "cli.h"

#include <stdint.h>

typedef struct{
    uint32_t width;
    uint32_t height;
    uint8_t *data;
} RgbImage;

typedef struct{
    uint32_t width;
    uint32_t height;
    float *data;
} GrayImage;

typedef struct{
    uint32_t width;
    uint32_t height;
    float *gx;
    float *gy;
} SobelMap;

AppStatus imageAllocRgb(uint32_t width, uint32_t height, RgbImage *outImg);
void imageFreeRgb(RgbImage *img);
void imageFreeGray(GrayImage *img);
void imageFreeSobel(SobelMap *map);

AppStatus imageCompositeToRgb(const uint8_t *srcPixels, uint32_t width, uint32_t height, int channels, const uint8_t bgRgb[3], RgbImage *outImg);

AppStatus imageLoadStatic(const char *path, const uint8_t bgRgb[3], RgbImage *outImg);

AppStatus imageComputeTargetSize(uint32_t srcW, uint32_t srcH, const CliConfig *config, uint16_t *outW, uint16_t *outH);

AppStatus imageResizeArea(const RgbImage *src, uint16_t dstW, uint16_t dstH, RgbImage *outDst);

AppStatus imageToGrayscale(const RgbImage *src, GrayImage *outGray);
AppStatus imageComputeSobel(const GrayImage *gray, SobelMap *outSobel);

#endif