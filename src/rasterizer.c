#include "rasterizer.h"
#include "font8x16.h"

#include <stddef.h>
#include <stdio.h>

AppStatus rasterizeAllocCanvas(uint16_t gridW, uint16_t gridH, RgbImage *outCanvas){
    if(!outCanvas || gridW == 0 || gridH == 0){
        return APP_ERR_CLI;
    }

    uint32_t imgW = (uint32_t)gridW * FONT8X16_WIDTH;
    uint32_t imgH = (uint32_t)gridH * FONT8X16_HEIGHT;
    return imageAllocRgb(imgW, imgH, outCanvas);
}

AppStatus rasterizeFrameInto(const AsciiFrame *frame, const uint8_t bgRgb[3], RgbImage *canvas){
    if(!frame || !frame->cells || !bgRgb || !canvas || !canvas->data){
        return APP_ERR_CLI;
    }

    uint32_t expectedW = (uint32_t)frame->width * FONT8X16_WIDTH;
    uint32_t expectedH = (uint32_t)frame->height * FONT8X16_HEIGHT;
    if(canvas->width != expectedW || canvas->height != expectedH){
        fprintf(stderr, "Error: Rasterizer canvas dimensions do not match ASCII frame.\n");
        return APP_ERR_CLI;
    }

    size_t rowStrideBytes = (size_t)canvas->width * 3u;

    for(uint16_t cy = 0; cy < frame->height; cy++){
        size_t cellRowOffset = (size_t)cy * (size_t)frame->width;
        size_t basePy = (size_t)cy * FONT8X16_HEIGHT;

        for(uint16_t cx = 0; cx < frame->width; cx++){
            const AsciiCell *cell = &frame->cells[cellRowOffset + cx];

            uint8_t ch = cell->ch;
            if(ch < FONT8X16_FIRST_CHAR || ch > FONT8X16_LAST_CHAR){
                ch = FONT8X16_FIRST_CHAR;
            }

            const uint8_t *glyph = FONT8X16[ch - FONT8X16_FIRST_CHAR];
            size_t basePxBytes = (size_t)cx * FONT8X16_WIDTH * 3u;

            for(uint32_t gy = 0; gy < FONT8X16_HEIGHT; gy++){
                uint8_t bits = glyph[gy];
                uint8_t *dst = canvas->data + (basePy + gy) * rowStrideBytes + basePxBytes;

                for(uint32_t gx = 0; gx < FONT8X16_WIDTH; gx++){
                    bool isFg = (bits & (uint8_t)(0x80u >> gx)) != 0;
                    if(isFg){
                        dst[0] = cell->r;
                        dst[1] = cell->g;
                        dst[2] = cell->b;
                    }
                    else{
                        dst[0] = bgRgb[0];
                        dst[1] = bgRgb[1];
                        dst[2] = bgRgb[2];
                    }
                    dst += 3;
                }
            }
        }
    }

    return APP_OK;
}

AppStatus rasterizeFrame(const AsciiFrame *frame, const uint8_t bgRgb[3], RgbImage *outCanvas){
    if(!frame || !bgRgb || !outCanvas){
        return APP_ERR_CLI;
    }

    AppStatus status = rasterizeAllocCanvas(frame->width, frame->height, outCanvas);
    if(status != APP_OK){
        return status;
    }

    status = rasterizeFrameInto(frame, bgRgb, outCanvas);
    if(status != APP_OK){
        imageFreeRgb(outCanvas);
    }

    return status;
}