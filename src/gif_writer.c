#include "gif_writer.h"
#include "ascii.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define LZW_MIN_CODE_SIZE 8u
#define LZW_CLEAR_CODE    256u
#define LZW_EOI_CODE      257u
#define LZW_FIRST_FREE    258u
#define LZW_MAX_CODES     4096u
#define LZW_HASH_SIZE     8192u
#define LZW_HASH_MASK     (LZW_HASH_SIZE - 1u)

typedef struct{
    uint32_t keys[LZW_HASH_SIZE];
    uint16_t codes[LZW_HASH_SIZE];
    uint32_t gens[LZW_HASH_SIZE];
    uint32_t curGen;
} LzwDict;

typedef struct{
    FILE *fp;
    uint32_t bitBuf;
    uint32_t bitCount;
    uint8_t subBlock[255];
    uint8_t subLen;
    bool ioError;
} LzwBitWriter;

static void writeU16Le(uint8_t *dst, uint16_t val){
    dst[0] = (uint8_t)(val & 0xFFu);
    dst[1] = (uint8_t)((val >> 8) & 0xFFu);
}

static void lzwDictReset(LzwDict *dict){
    dict->curGen++;
    if(dict->curGen == 0u){
        memset(dict->gens, 0, sizeof(dict->gens));
        dict->curGen = 1u;
    }
}

static uint32_t lzwHashKey(uint32_t key){
    return ((key * 2654435761u) >> 19) & LZW_HASH_MASK;
}

static int32_t lzwDictFind(const LzwDict *dict, uint16_t prefix, uint8_t suffix){
    uint32_t key = ((uint32_t)prefix << 8) | (uint32_t)suffix;
    uint32_t slot = lzwHashKey(key);

    while(dict->gens[slot] == dict->curGen){
        if(dict->keys[slot] == key){
            return (int32_t)dict->codes[slot];
        }
        slot = (slot + 1u) & LZW_HASH_MASK;
    }

    return -1;
}

static void lzwDictInsert(LzwDict *dict, uint16_t prefix, uint8_t suffix, uint16_t code){
    uint32_t key = ((uint32_t)prefix << 8) | (uint32_t)suffix;
    uint32_t slot = lzwHashKey(key);

    while(dict->gens[slot] == dict->curGen){
        slot = (slot + 1u) & LZW_HASH_MASK;
    }

    dict->gens[slot] = dict->curGen;
    dict->keys[slot] = key;
    dict->codes[slot] = code;
}

static void lzwFlushSubBlock(LzwBitWriter *bw){
    if(bw->ioError || bw->subLen == 0u){
        return;
    }

    if(fputc((int)bw->subLen, bw->fp) == EOF ||
       fwrite(bw->subBlock, 1u, (size_t)bw->subLen, bw->fp) != (size_t)bw->subLen){
        bw->ioError = true;
    }
    bw->subLen = 0u;
}

static void lzwBitPut(LzwBitWriter *bw, uint16_t code, uint32_t bits){
    if(bw->ioError){
        return;
    }

    bw->bitBuf |= ((uint32_t)code << bw->bitCount);
    bw->bitCount += bits;

    while(bw->bitCount >= 8u){
        bw->subBlock[bw->subLen++] = (uint8_t)(bw->bitBuf & 0xFFu);
        bw->bitBuf >>= 8u;
        bw->bitCount -= 8u;
        if(bw->subLen == 255u){
            lzwFlushSubBlock(bw);
        }
    }
}

static bool lzwBitFinish(LzwBitWriter *bw){
    if(bw->bitCount > 0u && !bw->ioError){
        bw->subBlock[bw->subLen++] = (uint8_t)(bw->bitBuf & 0xFFu);
        bw->bitBuf = 0u;
        bw->bitCount = 0u;
        if(bw->subLen == 255u){
            lzwFlushSubBlock(bw);
        }
    }

    lzwFlushSubBlock(bw);

    if(!bw->ioError && fputc(0x00, bw->fp) == EOF){
        bw->ioError = true;
    }

    return !bw->ioError;
}

static bool writeLzwRect(FILE *fp, const uint8_t *indices, uint16_t fullW,
                         uint16_t rectX, uint16_t rectY, uint16_t rectW, uint16_t rectH){
    if(fputc((int)LZW_MIN_CODE_SIZE, fp) == EOF){
        return false;
    }

    LzwDict *dict = (LzwDict *)calloc(1u, sizeof(LzwDict));
    if(!dict){
        return false;
    }

    LzwBitWriter bw;
    memset(&bw, 0, sizeof(bw));
    bw.fp = fp;

    lzwDictReset(dict);
    uint32_t codeSize = LZW_MIN_CODE_SIZE + 1u;
    uint16_t nextCode = LZW_FIRST_FREE;

    lzwBitPut(&bw, LZW_CLEAR_CODE, codeSize);

    uint16_t prefix = (uint16_t)indices[(size_t)rectY * fullW + rectX];
    bool firstPixel = true;

    for(uint16_t ry = 0; ry < rectH && !bw.ioError; ry++){
        const uint8_t *row = indices + (size_t)(rectY + ry) * fullW + rectX;

        for(uint16_t rx = 0; rx < rectW && !bw.ioError; rx++){
            if(firstPixel){
                firstPixel = false;
                continue;
            }

            uint8_t k = row[rx];
            int32_t found = lzwDictFind(dict, prefix, k);
            if(found >= 0){
                prefix = (uint16_t)found;
            }
            else{
                lzwBitPut(&bw, prefix, codeSize);

                if(nextCode < LZW_MAX_CODES){
                    lzwDictInsert(dict, prefix, k, nextCode);
                    if((uint32_t)nextCode == (1u << codeSize) && codeSize < 12u){
                        codeSize++;
                    }
                    nextCode++;
                }
                else{
                    lzwBitPut(&bw, LZW_CLEAR_CODE, codeSize);
                    lzwDictReset(dict);
                    codeSize = LZW_MIN_CODE_SIZE + 1u;
                    nextCode = LZW_FIRST_FREE;
                }

                prefix = (uint16_t)k;
            }
        }
    }

    lzwBitPut(&bw, prefix, codeSize);
    if((uint32_t)nextCode == (1u << codeSize) && codeSize < 12u){
        codeSize++;
    }
    lzwBitPut(&bw, LZW_EOI_CODE, codeSize);

    bool ok = lzwBitFinish(&bw);
    free(dict);
    return ok;
}

AppStatus gifWriterOpen(const char *path, uint32_t width, uint32_t height,
                        const uint8_t bgRgb[3], GifAnimWriter *outWriter){
    if(!path || !bgRgb || !outWriter || width == 0 || height == 0){
        return APP_ERR_CLI;
    }
    if(width > (uint32_t)UINT16_MAX || height > (uint32_t)UINT16_MAX){
        fprintf(stderr, "Error: GIF dimensions %ux%u exceed 16-bit GIF89a limit.\n",
                width, height);
        return APP_ERR_IO;
    }

    memset(outWriter, 0, sizeof(*outWriter));

    size_t pixelCount = (size_t)width * (size_t)height;
    GifAnimWriter writer = {0};
    AppStatus status = APP_OK;

    writer.width = (uint16_t)width;
    writer.height = (uint16_t)height;
    memcpy(writer.bgRgb, bgRgb, 3u);

    writer.currIdx = (uint8_t *)malloc(pixelCount);
    writer.prevIdx = (uint8_t *)malloc(pixelCount);
    if(!writer.currIdx || !writer.prevIdx){
        fprintf(stderr, "Error: Failed to allocate GIF index buffers (%ux%u).\n", width, height);
        status = APP_ERR_MEM;
        goto cleanup;
    }

    writer.fp = fopen(path, "wb");
    if(!writer.fp){
        fprintf(stderr, "Error: Failed to open '%s' for GIF output.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    /* 6-byte GIF89a Header + 7-byte Logical Screen Descriptor */
    uint8_t lsd[13];
    lsd[0] = 'G';
    lsd[1] = 'I';
    lsd[2] = 'F';
    lsd[3] = '8';
    lsd[4] = '9';
    lsd[5] = 'a';
    writeU16Le(lsd + 6, writer.width);
    writeU16Le(lsd + 8, writer.height);
    lsd[10] = 0xF7u; /* Global Color Table present, 8-bit res, 256 entries */
    lsd[11] = 0x00u; /* Background index 0 */
    lsd[12] = 0x00u; /* Default pixel aspect ratio */

    if(fwrite(lsd, 1u, sizeof(lsd), writer.fp) != sizeof(lsd)){
        fprintf(stderr, "Error: Failed to write GIF89a header to '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    /* 768-byte Global Color Table: index 0 = exact bgRgb, 1..255 = xterm-256 */
    uint8_t gct[768];
    gct[0] = bgRgb[0];
    gct[1] = bgRgb[1];
    gct[2] = bgRgb[2];

    for(uint32_t i = 1u; i < 256u; i++){
        uint8_t rgb[3];
        asciiXterm256ToRgb((uint8_t)i, rgb);
        gct[i * 3u + 0u] = rgb[0];
        gct[i * 3u + 1u] = rgb[1];
        gct[i * 3u + 2u] = rgb[2];
    }

    if(fwrite(gct, 1u, sizeof(gct), writer.fp) != sizeof(gct)){
        fprintf(stderr, "Error: Failed to write GIF global color table to '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    /* 19-byte NETSCAPE2.0 Infinite Loop Application Extension */
    static const uint8_t NETSCAPE_EXT[19] = {
        0x21u, 0xFFu, 0x0Bu,
        'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0',
        0x03u, 0x01u, 0x00u, 0x00u, 0x00u
    };

    if(fwrite(NETSCAPE_EXT, 1u, sizeof(NETSCAPE_EXT), writer.fp) != sizeof(NETSCAPE_EXT)){
        fprintf(stderr, "Error: Failed to write GIF loop extension to '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    *outWriter = writer;
    writer.fp = NULL;
    writer.currIdx = NULL;
    writer.prevIdx = NULL;

cleanup:
    gifWriterAbort(&writer);
    return status;
}

AppStatus gifWriterWriteFrame(GifAnimWriter *writer, const RgbImage *canvas, uint16_t delayMs){
    if(!writer || !writer->fp || !writer->currIdx || !canvas || !canvas->data){
        return APP_ERR_CLI;
    }
    if(canvas->width != (uint32_t)writer->width || canvas->height != (uint32_t)writer->height){
        fprintf(stderr, "Error: GIF frame canvas dimensions do not match writer.\n");
        return APP_ERR_CLI;
    }

    size_t pixelCount = (size_t)writer->width * (size_t)writer->height;
    const uint8_t *rgb = canvas->data;
    const uint8_t bgR = writer->bgRgb[0];
    const uint8_t bgG = writer->bgRgb[1];
    const uint8_t bgB = writer->bgRgb[2];

    for(size_t i = 0; i < pixelCount; i++){
        uint8_t r = rgb[i * 3u + 0u];
        uint8_t g = rgb[i * 3u + 1u];
        uint8_t b = rgb[i * 3u + 2u];

        if(r == bgR && g == bgG && b == bgB){
            writer->currIdx[i] = 0u;
        }
        else{
            writer->currIdx[i] = asciiRgbToXterm256(r, g, b);
        }
    }

    uint16_t rectX = 0u;
    uint16_t rectY = 0u;
    uint16_t rectW = writer->width;
    uint16_t rectH = writer->height;

    if(writer->hasPrev){
        uint16_t minX = writer->width;
        uint16_t minY = writer->height;
        uint16_t maxX = 0u;
        uint16_t maxY = 0u;
        bool anyDiff = false;

        for(uint16_t y = 0; y < writer->height; y++){
            size_t rowOff = (size_t)y * writer->width;
            for(uint16_t x = 0; x < writer->width; x++){
                if(writer->currIdx[rowOff + x] != writer->prevIdx[rowOff + x]){
                    if(!anyDiff){
                        minX = maxX = x;
                        minY = maxY = y;
                        anyDiff = true;
                    }
                    else{
                        if(x < minX){
                            minX = x;
                        }
                        if(x > maxX){
                            maxX = x;
                        }
                        if(y < minY){
                            minY = y;
                        }
                        if(y > maxY){
                            maxY = y;
                        }
                    }
                }
            }
        }

        if(anyDiff){
            rectX = minX;
            rectY = minY;
            rectW = (uint16_t)(maxX - minX + 1u);
            rectH = (uint16_t)(maxY - minY + 1u);
        }
        else{
            rectX = 0u;
            rectY = 0u;
            rectW = 1u;
            rectH = 1u;
        }
    }

    uint32_t delayCs = ((uint32_t)delayMs + 5u) / 10u;
    if(delayCs < 2u){
        delayCs = 2u;
    }
    if(delayCs > (uint32_t)UINT16_MAX){
        delayCs = UINT16_MAX;
    }

    /* 8-byte Graphic Control Extension (disposal = 1: keep previous canvas) */
    uint8_t gce[8];
    gce[0] = 0x21u;
    gce[1] = 0xF9u;
    gce[2] = 0x04u;
    gce[3] = 0x04u;
    writeU16Le(gce + 4, (uint16_t)delayCs);
    gce[6] = 0x00u;
    gce[7] = 0x00u;

    if(fwrite(gce, 1u, sizeof(gce), writer->fp) != sizeof(gce)){
        fprintf(stderr, "Error: Failed to write GIF graphic control extension.\n");
        return APP_ERR_IO;
    }

    /* 10-byte Image Descriptor */
    uint8_t imgDesc[10];
    imgDesc[0] = 0x2Cu;
    writeU16Le(imgDesc + 1, rectX);
    writeU16Le(imgDesc + 3, rectY);
    writeU16Le(imgDesc + 5, rectW);
    writeU16Le(imgDesc + 7, rectH);
    imgDesc[9] = 0x00u;

    if(fwrite(imgDesc, 1u, sizeof(imgDesc), writer->fp) != sizeof(imgDesc)){
        fprintf(stderr, "Error: Failed to write GIF image descriptor.\n");
        return APP_ERR_IO;
    }

    if(!writeLzwRect(writer->fp, writer->currIdx, writer->width, rectX, rectY, rectW, rectH)){
        fprintf(stderr, "Error: Failed to encode/write GIF LZW frame data.\n");
        return APP_ERR_IO;
    }

    uint8_t *swap = writer->prevIdx;
    writer->prevIdx = writer->currIdx;
    writer->currIdx = swap;
    writer->hasPrev = true;
    writer->framesWritten++;
    return APP_OK;
}

AppStatus gifWriterFinish(GifAnimWriter *writer){
    if(!writer || !writer->fp){
        return APP_ERR_CLI;
    }

    AppStatus status = APP_OK;

    if(writer->framesWritten == 0u){
        fprintf(stderr, "Error: Cannot finalize GIF file with zero frames.\n");
        status = APP_ERR_IO;
        goto cleanup;
    }

    if(fputc(0x3B, writer->fp) == EOF || fflush(writer->fp) != 0){
        fprintf(stderr, "Error: Failed to write GIF trailer.\n");
        status = APP_ERR_IO;
    }

cleanup:
    if(writer->fp){
        if(fclose(writer->fp) != 0 && status == APP_OK){
            fprintf(stderr, "Error: Failed to close GIF output file.\n");
            status = APP_ERR_IO;
        }
        writer->fp = NULL;
    }
    free(writer->currIdx);
    free(writer->prevIdx);
    writer->currIdx = NULL;
    writer->prevIdx = NULL;
    writer->hasPrev = false;
    return status;
}

void gifWriterAbort(GifAnimWriter *writer){
    if(!writer){
        return;
    }

    if(writer->fp){
        fclose(writer->fp);
        writer->fp = NULL;
    }
    free(writer->currIdx);
    free(writer->prevIdx);
    writer->currIdx = NULL;
    writer->prevIdx = NULL;
    writer->hasPrev = false;
    writer->framesWritten = 0u;
}