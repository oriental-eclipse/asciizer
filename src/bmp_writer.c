#include "bmp_writer.h"

#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define BMP_FILE_HEADER_SIZE  14u
#define BMP_INFO_HEADER_SIZE  40u
#define BMP_TOTAL_HEADER_SIZE (BMP_FILE_HEADER_SIZE + BMP_INFO_HEADER_SIZE)

static void writeU16Le(uint8_t *dst, uint16_t val){
    dst[0] = (uint8_t)(val & 0xFFu);
    dst[1] = (uint8_t)((val >> 8) & 0xFFu);
}

static void writeU32Le(uint8_t *dst, uint32_t val){
    dst[0] = (uint8_t)(val & 0xFFu);
    dst[1] = (uint8_t)((val >> 8) & 0xFFu);
    dst[2] = (uint8_t)((val >> 16) & 0xFFu);
    dst[3] = (uint8_t)((val >> 24) & 0xFFu);
}

AppStatus bmpWriteRgbImage(const char *path, const RgbImage *img){
    if(!path || !img || !img->data || img->width == 0 || img->height == 0){
        return APP_ERR_CLI;
    }
    if(img->width > (uint32_t)INT32_MAX || img->height > (uint32_t)INT32_MAX){
        fprintf(stderr, "Error: BMP dimensions %ux%u exceed format limit.\n",
                img->width, img->height);
        return APP_ERR_IO;
    }
    if(img->width > (UINT32_MAX - 3u) / 3u){
        fprintf(stderr, "Error: BMP scanline width overflows 32-bit limit.\n");
        return APP_ERR_IO;
    }

    uint32_t rowStride = (img->width * 3u + 3u) & ~3u;
    uint64_t pixelBytes64 = (uint64_t)rowStride * (uint64_t)img->height;
    uint64_t fileBytes64 = (uint64_t)BMP_TOTAL_HEADER_SIZE + pixelBytes64;

    if(fileBytes64 > (uint64_t)UINT32_MAX){
        fprintf(stderr, "Error: BMP file size exceeds 4 GiB format limit.\n");
        return APP_ERR_IO;
    }

    FILE *fp = NULL;
    uint8_t *rowBuf = NULL;
    AppStatus status = APP_OK;

    rowBuf = (uint8_t *)calloc((size_t)rowStride, 1u);
    if(!rowBuf){
        fprintf(stderr, "Error: Failed to allocate BMP scanline buffer.\n");
        return APP_ERR_MEM;
    }

    fp = fopen(path, "wb");
    if(!fp){
        fprintf(stderr, "Error: Failed to open '%s' for writing.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    uint8_t hdr[BMP_TOTAL_HEADER_SIZE] = {0};

    /* 14-byte BITMAPFILEHEADER */
    hdr[0] = 'B';
    hdr[1] = 'M';
    writeU32Le(hdr + 2, (uint32_t)fileBytes64);
    writeU32Le(hdr + 10, BMP_TOTAL_HEADER_SIZE);

    /* 40-byte BITMAPINFOHEADER */
    writeU32Le(hdr + 14, BMP_INFO_HEADER_SIZE);
    writeU32Le(hdr + 18, img->width);
    writeU32Le(hdr + 22, img->height);
    writeU16Le(hdr + 26, 1u);
    writeU16Le(hdr + 28, 24u);
    writeU32Le(hdr + 30, 0u);
    writeU32Le(hdr + 34, (uint32_t)pixelBytes64);
    writeU32Le(hdr + 38, 2835u);
    writeU32Le(hdr + 42, 2835u);

    if(fwrite(hdr, 1, BMP_TOTAL_HEADER_SIZE, fp) != BMP_TOTAL_HEADER_SIZE){
        fprintf(stderr, "Error: Failed to write BMP header to '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    size_t srcRowBytes = (size_t)img->width * 3u;

    for(uint32_t row = 0; row < img->height; row++){
        uint32_t srcY = img->height - 1u - row;
        const uint8_t *src = img->data + (size_t)srcY * srcRowBytes;

        for(uint32_t x = 0; x < img->width; x++){
            rowBuf[(size_t)x * 3u + 0u] = src[(size_t)x * 3u + 2u];
            rowBuf[(size_t)x * 3u + 1u] = src[(size_t)x * 3u + 1u];
            rowBuf[(size_t)x * 3u + 2u] = src[(size_t)x * 3u + 0u];
        }

        if(fwrite(rowBuf, 1, (size_t)rowStride, fp) != (size_t)rowStride){
            fprintf(stderr, "Error: Failed to write BMP pixel data to '%s'.\n", path);
            status = APP_ERR_IO;
            goto cleanup;
        }
    }

    if(fflush(fp) != 0){
        fprintf(stderr, "Error: Failed to flush BMP output '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

cleanup:
    if(fp){
        if(fclose(fp) != 0 && status == APP_OK){
            fprintf(stderr, "Error: Failed to close BMP output '%s'.\n", path);
            status = APP_ERR_IO;
        }
    }
    free(rowBuf);
    return status;
}