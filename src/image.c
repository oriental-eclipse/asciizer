#include "image.h"
#include "stb_image.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool mulSizeChecked(size_t a, size_t b, size_t *out){
    if(a != 0 && b > SIZE_MAX / a){
        return false;
    }

    *out = a * b;
    return true;
}

AppStatus imageAllocRgb(uint32_t width, uint32_t height, RgbImage *outImg){
    if(!outImg || width == 0 || height == 0){
        return APP_ERR_CLI;
    }

    outImg->width = 0;
    outImg->height = 0;
    outImg->data = NULL;

    size_t pixelCount = 0;
    size_t byteCount = 0;

    if(!mulSizeChecked((size_t)width, (size_t)height, &pixelCount) ||
       !mulSizeChecked(pixelCount, 3, &byteCount)){
        fprintf(stderr, "Error: Image dimensions %ux%u overflow memory bounds.\n", width, height);
        return APP_ERR_MEM;
    }

    uint8_t *buf = (uint8_t *)malloc(byteCount);
    if(!buf){
        fprintf(stderr, "Error: Failed to allocate RGB image buffer (%ux%u).\n", width, height);
        return APP_ERR_MEM;
    }

    outImg->width = width;
    outImg->height = height;
    outImg->data = buf;
    return APP_OK;
}

void imageFreeRgb(RgbImage *img){
    if(!img){
        return;
    }

    free(img->data);
    img->data = NULL;
    img->width = 0;
    img->height = 0;
}

void imageFreeGray(GrayImage *img){
    if(!img){
        return;
    }

    free(img->data);
    img->data = NULL;
    img->width = 0;
    img->height = 0;
}

void imageFreeSobel(SobelMap *map){
    if(!map){
        return;
    }

    free(map->gx);
    free(map->gy);
    map->gx = NULL;
    map->gy = NULL;
    map->width = 0;
    map->height = 0;
}

static uint8_t blendChannel(uint8_t src, uint8_t bg, uint8_t alpha){
    uint32_t blended = ((uint32_t)src * alpha) +
                       ((uint32_t)bg * (255u - alpha)) +
                       127u;
    return (uint8_t)(blended / 255u);
}

AppStatus imageCompositeToRgb(const uint8_t *srcPixels, uint32_t width, uint32_t height,
                              int channels, const uint8_t bgRgb[3], RgbImage *outImg){
    if(!srcPixels || !bgRgb || !outImg || width == 0 || height == 0){
        return APP_ERR_CLI;
    }
    if(channels < 1 || channels > 4){
        fprintf(stderr, "Error: Unsupported channel count (%d).\n", channels);
        return APP_ERR_IO;
    }

    AppStatus status = imageAllocRgb(width, height, outImg);
    if(status != APP_OK){
        return status;
    }

    size_t totalPixels = (size_t)width * (size_t)height;
    uint8_t *dst = outImg->data;

    if(channels == 3){
        memcpy(dst, srcPixels, totalPixels * 3);
    }
    else if(channels == 1){
        for(size_t i = 0; i < totalPixels; i++){
            uint8_t g = srcPixels[i];
            dst[i * 3 + 0] = g;
            dst[i * 3 + 1] = g;
            dst[i * 3 + 2] = g;
        }
    }
    else if(channels == 2){
        for(size_t i = 0; i < totalPixels; i++){
            uint8_t g = srcPixels[i * 2 + 0];
            uint8_t a = srcPixels[i * 2 + 1];
            dst[i * 3 + 0] = blendChannel(g, bgRgb[0], a);
            dst[i * 3 + 1] = blendChannel(g, bgRgb[1], a);
            dst[i * 3 + 2] = blendChannel(g, bgRgb[2], a);
        }
    }
    else{
        for(size_t i = 0; i < totalPixels; i++){
            uint8_t r = srcPixels[i * 4 + 0];
            uint8_t g = srcPixels[i * 4 + 1];
            uint8_t b = srcPixels[i * 4 + 2];
            uint8_t a = srcPixels[i * 4 + 3];
            dst[i * 3 + 0] = blendChannel(r, bgRgb[0], a);
            dst[i * 3 + 1] = blendChannel(g, bgRgb[1], a);
            dst[i * 3 + 2] = blendChannel(b, bgRgb[2], a);
        }
    }

    return APP_OK;
}

AppStatus imageLoadStatic(const char *path, const uint8_t bgRgb[3], RgbImage *outImg){
    if(!path || !bgRgb || !outImg){
        return APP_ERR_CLI;
    }

    outImg->width = 0;
    outImg->height = 0;
    outImg->data = NULL;

    int w = 0;
    int h = 0;
    int channels = 0;
    unsigned char *raw = stbi_load(path, &w, &h, &channels, 0);

    if(!raw){
        fprintf(stderr, "Error: Failed to load image '%s': %s\n",
                path, stbi_failure_reason());
        return APP_ERR_IO;
    }

    AppStatus status = APP_OK;
    if(w <= 0 || h <= 0 || channels < 1 || channels > 4){
        fprintf(stderr, "Error: Invalid image metadata in '%s' (%dx%d, %d ch).\n",
                path, w, h, channels);
        status = APP_ERR_IO;
        goto cleanup;
    }

    status = imageCompositeToRgb(raw, (uint32_t)w, (uint32_t)h, channels, bgRgb, outImg);

cleanup:
    stbi_image_free(raw);
    return status;
}

static uint16_t clampDimension(double val){
    if(!isfinite(val) || val < 1.0){
        return 1;
    }
    if(val >= (double)MAX_GRID_DIM){
        return (uint16_t)MAX_GRID_DIM;
    }

    return (uint16_t)(val + 0.5);
}

AppStatus imageComputeTargetSize(uint32_t srcW, uint32_t srcH, const CliConfig *config,
                                 uint16_t *outW, uint16_t *outH){
    if(!config || !outW || !outH || srcW == 0 || srcH == 0 || config->charRatio <= 0.0f){
        return APP_ERR_CLI;
    }

    double wSrc = (double)srcW;
    double hSrc = (double)srcH;
    double ratio = (double)config->charRatio;

    if(config->scaleSet){
        double scale = (double)config->scale;
        *outW = clampDimension(wSrc * scale);
        *outH = clampDimension((hSrc * scale) / ratio);
    }
    else if(config->widthSet && config->heightSet){
        *outW = config->width;
        *outH = config->height;
    }
    else if(config->heightSet && !config->widthSet){
        *outH = config->height;
        *outW = clampDimension((double)config->height * (wSrc / hSrc) * ratio);
    }
    else{
        *outW = config->width;
        *outH = clampDimension((double)config->width * (hSrc / wSrc) / ratio);
    }

    return APP_OK;
}

AppStatus imageResizeArea(const RgbImage *src, uint16_t dstW, uint16_t dstH, RgbImage *outDst){
    if(!src || !src->data || !outDst || src->width == 0 || src->height == 0 ||
       dstW == 0 || dstH == 0){
        return APP_ERR_CLI;
    }

    AppStatus status = imageAllocRgb(dstW, dstH, outDst);
    if(status != APP_OK){
        return status;
    }

    uint32_t srcW = src->width;
    uint32_t srcH = src->height;

    for(uint32_t y = 0; y < (uint32_t)dstH; y++){
        uint32_t y0 = (uint32_t)(((uint64_t)y * srcH) / dstH);
        uint32_t y1 = (uint32_t)(((uint64_t)(y + 1) * srcH) / dstH);
        if(y1 <= y0){
            y1 = y0 + 1;
        }

        for(uint32_t x = 0; x < (uint32_t)dstW; x++){
            uint32_t x0 = (uint32_t)(((uint64_t)x * srcW) / dstW);
            uint32_t x1 = (uint32_t)(((uint64_t)(x + 1) * srcW) / dstW);
            if(x1 <= x0){
                x1 = x0 + 1;
            }

            uint64_t sumR = 0;
            uint64_t sumG = 0;
            uint64_t sumB = 0;

            for(uint32_t sy = y0; sy < y1; sy++){
                size_t rowOffset = (size_t)sy * srcW;

                for(uint32_t sx = x0; sx < x1; sx++){
                    size_t srcIdx = (rowOffset + sx) * 3;
                    sumR += src->data[srcIdx + 0];
                    sumG += src->data[srcIdx + 1];
                    sumB += src->data[srcIdx + 2];
                }
            }

            uint64_t count = (uint64_t)(x1 - x0) * (uint64_t)(y1 - y0);
            uint64_t half = count / 2;
            size_t dstIdx = ((size_t)y * dstW + x) * 3;

            outDst->data[dstIdx + 0] = (uint8_t)((sumR + half) / count);
            outDst->data[dstIdx + 1] = (uint8_t)((sumG + half) / count);
            outDst->data[dstIdx + 2] = (uint8_t)((sumB + half) / count);
        }
    }

    return APP_OK;
}

AppStatus imageToGrayscale(const RgbImage *src, GrayImage *outGray){
    if(!src || !src->data || !outGray || src->width == 0 || src->height == 0){
        return APP_ERR_CLI;
    }

    outGray->width = 0;
    outGray->height = 0;
    outGray->data = NULL;

    size_t pixelCount = 0;
    size_t byteCount = 0;

    if(!mulSizeChecked((size_t)src->width, (size_t)src->height, &pixelCount) ||
       !mulSizeChecked(pixelCount, sizeof(float), &byteCount)){
        fprintf(stderr, "Error: Grayscale buffer dimensions %ux%u overflow memory bounds.\n",
                src->width, src->height);
        return APP_ERR_MEM;
    }

    float *buf = (float *)malloc(byteCount);
    if(!buf){
        fprintf(stderr, "Error: Failed to allocate grayscale buffer (%ux%u).\n",
                src->width, src->height);
        return APP_ERR_MEM;
    }

    const float inv255 = 1.0f / 255.0f;

    for(size_t i = 0; i < pixelCount; i++){
        float r = (float)src->data[i * 3 + 0];
        float g = (float)src->data[i * 3 + 1];
        float b = (float)src->data[i * 3 + 2];

        buf[i] = (0.2126f * r + 0.7152f * g + 0.0722f * b) * inv255;
    }

    outGray->width = src->width;
    outGray->height = src->height;
    outGray->data = buf;
    return APP_OK;
}

AppStatus imageComputeSobel(const GrayImage *gray, SobelMap *outSobel){
    if(!gray || !gray->data || !outSobel || gray->width == 0 || gray->height == 0){
        return APP_ERR_CLI;
    }

    outSobel->width = 0;
    outSobel->height = 0;
    outSobel->gx = NULL;
    outSobel->gy = NULL;

    size_t pixelCount = 0;

    if(!mulSizeChecked((size_t)gray->width, (size_t)gray->height, &pixelCount) ||
       pixelCount > SIZE_MAX / sizeof(float)){
        fprintf(stderr, "Error: Sobel map dimensions %ux%u overflow memory bounds.\n",
                gray->width, gray->height);
        return APP_ERR_MEM;
    }

    AppStatus status = APP_OK;
    float *gx = (float *)calloc(pixelCount, sizeof(float));
    float *gy = (float *)calloc(pixelCount, sizeof(float));

    if(!gx || !gy){
        fprintf(stderr, "Error: Failed to allocate Sobel gradient buffers (%ux%u).\n",
                gray->width, gray->height);
        status = APP_ERR_MEM;
        goto cleanup;
    }

    static const float kernelX[3][3] = {
        {-1.0f, 0.0f, 1.0f},
        {-2.0f, 0.0f, 2.0f},
        {-1.0f, 0.0f, 1.0f}
    };
    static const float kernelY[3][3] = {
        {-1.0f, -2.0f, -1.0f},
        { 0.0f,  0.0f,  0.0f},
        { 1.0f,  2.0f,  1.0f}
    };

    ptrdiff_t w = (ptrdiff_t)gray->width;
    ptrdiff_t h = (ptrdiff_t)gray->height;

    for(ptrdiff_t y = 1; y < h - 1; y++){
        for(ptrdiff_t x = 1; x < w - 1; x++){
            float sumX = 0.0f;
            float sumY = 0.0f;

            for(ptrdiff_t ky = -1; ky <= 1; ky++){
                ptrdiff_t rowOffset = (y + ky) * w;

                for(ptrdiff_t kx = -1; kx <= 1; kx++){
                    float sample = gray->data[rowOffset + (x + kx)];
                    sumX += sample * kernelX[ky + 1][kx + 1];
                    sumY += sample * kernelY[ky + 1][kx + 1];
                }
            }

            ptrdiff_t idx = y * w + x;
            gx[idx] = sumX;
            gy[idx] = sumY;
        }
    }

    outSobel->width = gray->width;
    outSobel->height = gray->height;
    outSobel->gx = gx;
    outSobel->gy = gy;
    gx = NULL;
    gy = NULL;

cleanup:
    free(gx);
    free(gy);
    return status;
}