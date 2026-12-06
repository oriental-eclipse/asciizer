#include "asca_format.h"

#include <inttypes.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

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

static uint16_t readU16Le(const uint8_t *src){
    return (uint16_t)((uint16_t)src[0] |
                      ((uint16_t)src[1] << 8));
}

static uint32_t readU32Le(const uint8_t *src){
    return (uint32_t)src[0] |
           ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) |
           ((uint32_t)src[3] << 24);
}

static void packHeader(const AscaHeader *hdr, uint8_t outBuf[ASCA_HEADER_SIZE]){
    outBuf[0] = 'A';
    outBuf[1] = 'S';
    outBuf[2] = 'C';
    outBuf[3] = 'A';
    outBuf[4] = hdr->version;
    outBuf[5] = hdr->flags;
    writeU16Le(outBuf + 6, hdr->width);
    writeU16Le(outBuf + 8, hdr->height);
    writeU32Le(outBuf + 10, hdr->frameCount);
    writeU16Le(outBuf + 14, hdr->fpsX100);
    outBuf[16] = hdr->bgRgb[0];
    outBuf[17] = hdr->bgRgb[1];
    outBuf[18] = hdr->bgRgb[2];
    outBuf[19] = hdr->fontHint;
    outBuf[20] = hdr->reserved[0];
    outBuf[21] = hdr->reserved[1];
    outBuf[22] = hdr->reserved[2];
    outBuf[23] = hdr->reserved[3];
}

static bool unpackHeader(const uint8_t buf[ASCA_HEADER_SIZE], AscaHeader *outHdr){
    if(buf[0] != 'A' || buf[1] != 'S' || buf[2] != 'C' || buf[3] != 'A'){
        return false;
    }

    memset(outHdr, 0, sizeof(*outHdr));
    outHdr->version = buf[4];
    outHdr->flags = buf[5];
    outHdr->width = readU16Le(buf + 6);
    outHdr->height = readU16Le(buf + 8);
    outHdr->frameCount = readU32Le(buf + 10);
    outHdr->fpsX100 = readU16Le(buf + 14);
    outHdr->bgRgb[0] = buf[16];
    outHdr->bgRgb[1] = buf[17];
    outHdr->bgRgb[2] = buf[18];
    outHdr->fontHint = buf[19];
    outHdr->reserved[0] = buf[20];
    outHdr->reserved[1] = buf[21];
    outHdr->reserved[2] = buf[22];
    outHdr->reserved[3] = buf[23];
    return true;
}

static bool computeFrameStride(uint16_t width, uint16_t height, uint8_t bpp, uint64_t *outStride){
    uint64_t bytesPerCell = (bpp == 24) ? 4u : 2u;
    uint64_t cellCount = (uint64_t)width * (uint64_t)height;
    uint64_t payloadBytes = cellCount * bytesPerCell;
    uint64_t stride = (uint64_t)ASCA_FRAME_HEADER_SIZE + payloadBytes;

    if(stride > (uint64_t)SIZE_MAX){
        return false;
    }

    *outStride = stride;
    return true;
}

bool ascaHeaderIsAnimated(const AscaHeader *header){
    if(!header){
        return false;
    }

    return (header->flags & ASCA_FLAG_ANIMATED) != 0;
}

uint8_t ascaHeaderBpp(const AscaHeader *header){
    if(!header){
        return 8;
    }

    return ((header->flags & ASCA_FLAG_TRUECOLOR) != 0) ? 24 : 8;
}

uint16_t ascaResolveFrameDelayMs(const AscaHeader *header, uint16_t frameDelayMs){
    if(frameDelayMs > 0){
        return frameDelayMs;
    }
    if(!header || !ascaHeaderIsAnimated(header)){
        return 0;
    }
    if(header->fpsX100 > 0){
        uint32_t ms = (100000u + (uint32_t)(header->fpsX100 / 2u)) / (uint32_t)header->fpsX100;
        if(ms < 1u){
            ms = 1u;
        }
        if(ms > UINT16_MAX){
            ms = UINT16_MAX;
        }
        return (uint16_t)ms;
    }

    return 67u;
}

AppStatus ascaWriterOpen(const char *path, const AscaHeader *header, AscaWriter *outWriter){
    if(!path || !header || !outWriter){
        return APP_ERR_CLI;
    }

    memset(outWriter, 0, sizeof(*outWriter));

    if(header->width == 0 || header->width > MAX_GRID_DIM ||
       header->height == 0 || header->height > MAX_GRID_DIM){
        fprintf(stderr, "Error: Invalid .asca grid dimensions (%ux%u).\n",
                header->width, header->height);
        return APP_ERR_CLI;
    }
    if((header->flags & (uint8_t)~0x07u) != 0 ||
       (header->flags & ASCA_FLAG_CUSTOM_PALETTE) != 0){
        fprintf(stderr, "Error: Unsupported .asca header flags (0x%02X).\n", header->flags);
        return APP_ERR_CLI;
    }
    if(header->fontHint > ASCA_FONT_HINT_8X8){
        fprintf(stderr, "Error: Invalid .asca font hint (%u).\n", header->fontHint);
        return APP_ERR_CLI;
    }

    uint8_t bpp = ascaHeaderBpp(header);
    uint64_t frameStride = 0;
    if(!computeFrameStride(header->width, header->height, bpp, &frameStride)){
        fprintf(stderr, "Error: .asca frame size overflows memory bounds.\n");
        return APP_ERR_MEM;
    }

    AscaWriter writer = {0};
    AppStatus status = APP_OK;

    writer.header = *header;
    writer.header.version = ASCA_VERSION;
    writer.header.frameCount = 0;
    memset(writer.header.reserved, 0, sizeof(writer.header.reserved));

    writer.ioBufSize = (size_t)frameStride;
    writer.ioBuf = (uint8_t *)malloc(writer.ioBufSize);
    if(!writer.ioBuf){
        fprintf(stderr, "Error: Failed to allocate .asca write buffer.\n");
        status = APP_ERR_MEM;
        goto cleanup;
    }

    writer.fp = fopen(path, "wb");
    if(!writer.fp){
        fprintf(stderr, "Error: Failed to open '%s' for writing.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    uint8_t hdrBuf[ASCA_HEADER_SIZE];
    packHeader(&writer.header, hdrBuf);

    if(fwrite(hdrBuf, 1, ASCA_HEADER_SIZE, writer.fp) != ASCA_HEADER_SIZE){
        fprintf(stderr, "Error: Failed to write .asca header to '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    *outWriter = writer;
    writer.fp = NULL;
    writer.ioBuf = NULL;

cleanup:
    ascaWriterAbort(&writer);
    return status;
}

AppStatus ascaWriterWriteFrame(AscaWriter *writer, const AsciiFrame *frame){
    if(!writer || !writer->fp || !writer->ioBuf || !frame || !frame->cells){
        return APP_ERR_CLI;
    }

    uint8_t expectedBpp = ascaHeaderBpp(&writer->header);
    if(frame->width != writer->header.width ||
       frame->height != writer->header.height ||
       frame->bpp != expectedBpp){
        fprintf(stderr, "Error: Frame geometry or color depth does not match .asca header.\n");
        return APP_ERR_CLI;
    }
    if(!ascaHeaderIsAnimated(&writer->header) && writer->framesWritten >= 1u){
        fprintf(stderr, "Error: Cannot write multiple frames to a static .asca file.\n");
        return APP_ERR_CLI;
    }
    if(writer->framesWritten == UINT32_MAX){
        fprintf(stderr, "Error: .asca frame count exceeds 32-bit limit.\n");
        return APP_ERR_IO;
    }

    writeU16Le(writer->ioBuf + 0, frame->delayMs);
    writeU16Le(writer->ioBuf + 2, 0u);

    uint8_t *dst = writer->ioBuf + ASCA_FRAME_HEADER_SIZE;
    size_t totalCells = (size_t)frame->width * (size_t)frame->height;

    if(expectedBpp == 24){
        for(size_t i = 0; i < totalCells; i++){
            dst[0] = frame->cells[i].ch;
            dst[1] = frame->cells[i].r;
            dst[2] = frame->cells[i].g;
            dst[3] = frame->cells[i].b;
            dst += 4;
        }
    }
    else{
        for(size_t i = 0; i < totalCells; i++){
            dst[0] = frame->cells[i].ch;
            dst[1] = frame->cells[i].colorIndex;
            dst += 2;
        }
    }

    if(fwrite(writer->ioBuf, 1, writer->ioBufSize, writer->fp) != writer->ioBufSize){
        fprintf(stderr, "Error: Failed to write .asca frame %u.\n", writer->framesWritten);
        return APP_ERR_IO;
    }

    writer->framesWritten++;
    return APP_OK;
}

AppStatus ascaWriterFinish(AscaWriter *writer){
    if(!writer || !writer->fp){
        return APP_ERR_CLI;
    }

    AppStatus status = APP_OK;

    if(writer->framesWritten == 0){
        fprintf(stderr, "Error: Cannot finalize .asca file with zero frames.\n");
        status = APP_ERR_IO;
        goto cleanup;
    }

    writer->header.frameCount = writer->framesWritten;
    if(writer->framesWritten > 1u){
        writer->header.flags |= ASCA_FLAG_ANIMATED;
    }
    if(!ascaHeaderIsAnimated(&writer->header)){
        writer->header.fpsX100 = 0;
    }

    if(fseek(writer->fp, 0, SEEK_SET) != 0){
        fprintf(stderr, "Error: Failed to seek to .asca header for backpatching.\n");
        status = APP_ERR_IO;
        goto cleanup;
    }

    uint8_t hdrBuf[ASCA_HEADER_SIZE];
    packHeader(&writer->header, hdrBuf);

    if(fwrite(hdrBuf, 1, ASCA_HEADER_SIZE, writer->fp) != ASCA_HEADER_SIZE){
        fprintf(stderr, "Error: Failed to backpatch .asca header.\n");
        status = APP_ERR_IO;
        goto cleanup;
    }

    if(fflush(writer->fp) != 0){
        fprintf(stderr, "Error: Failed to flush .asca output stream.\n");
        status = APP_ERR_IO;
        goto cleanup;
    }

cleanup:
    if(writer->fp){
        if(fclose(writer->fp) != 0 && status == APP_OK){
            fprintf(stderr, "Error: Failed to close .asca output file.\n");
            status = APP_ERR_IO;
        }
        writer->fp = NULL;
    }
    free(writer->ioBuf);
    writer->ioBuf = NULL;
    writer->ioBufSize = 0;
    return status;
}

void ascaWriterAbort(AscaWriter *writer){
    if(!writer){
        return;
    }

    if(writer->fp){
        fclose(writer->fp);
        writer->fp = NULL;
    }
    free(writer->ioBuf);
    writer->ioBuf = NULL;
    writer->ioBufSize = 0;
    writer->framesWritten = 0;
}

AppStatus ascaReaderOpen(const char *path, AscaReader *outReader){
    if(!path || !outReader){
        return APP_ERR_CLI;
    }

    memset(outReader, 0, sizeof(*outReader));

    AscaReader reader = {0};
    AppStatus status = APP_OK;

    reader.fp = fopen(path, "rb");
    if(!reader.fp){
        fprintf(stderr, "Error: Failed to open '%s' for reading.\n", path);
        return APP_ERR_IO;
    }

    uint8_t hdrBuf[ASCA_HEADER_SIZE];
    if(fread(hdrBuf, 1, ASCA_HEADER_SIZE, reader.fp) != ASCA_HEADER_SIZE){
        fprintf(stderr, "Error: '%s' is too small to contain an .asca header.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    if(!unpackHeader(hdrBuf, &reader.header)){
        fprintf(stderr, "Error: Invalid .asca magic bytes in '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    const AscaHeader *hdr = &reader.header;
    if(hdr->version != ASCA_VERSION){
        fprintf(stderr, "Error: Unsupported .asca version %u in '%s' (expected %u).\n",
                hdr->version, path, ASCA_VERSION);
        status = APP_ERR_IO;
        goto cleanup;
    }
    if((hdr->flags & (uint8_t)~0x07u) != 0){
        fprintf(stderr, "Error: Unknown .asca header flags (0x%02X) in '%s'.\n",
                hdr->flags, path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    bool hasPalette = (hdr->flags & ASCA_FLAG_CUSTOM_PALETTE) != 0;
    bool isTruecolor = (hdr->flags & ASCA_FLAG_TRUECOLOR) != 0;
    bool isAnimated = (hdr->flags & ASCA_FLAG_ANIMATED) != 0;

    if(hasPalette && isTruecolor){
        fprintf(stderr, "Error: Invalid .asca flags in '%s' (custom palette set in 24-bit mode).\n",
                path);
        status = APP_ERR_IO;
        goto cleanup;
    }
    if(hdr->width == 0 || hdr->width > MAX_GRID_DIM ||
       hdr->height == 0 || hdr->height > MAX_GRID_DIM){
        fprintf(stderr, "Error: Invalid .asca dimensions (%ux%u) in '%s'.\n",
                hdr->width, hdr->height, path);
        status = APP_ERR_IO;
        goto cleanup;
    }
    if(hdr->frameCount == 0){
        fprintf(stderr, "Error: Invalid .asca frame count (0) in '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }
    if(!isAnimated && hdr->frameCount != 1u){
        fprintf(stderr, "Error: Static .asca file '%s' claims %u frames (expected 1).\n",
                path, hdr->frameCount);
        status = APP_ERR_IO;
        goto cleanup;
    }
    if(hdr->fontHint > ASCA_FONT_HINT_8X8){
        fprintf(stderr, "Error: Invalid .asca font hint (%u) in '%s'.\n",
                hdr->fontHint, path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    uint8_t bpp = ascaHeaderBpp(hdr);
    if(!computeFrameStride(hdr->width, hdr->height, bpp, &reader.frameStride)){
        fprintf(stderr, "Error: .asca frame size overflows memory bounds in '%s'.\n", path);
        status = APP_ERR_MEM;
        goto cleanup;
    }

    reader.hasCustomPalette = hasPalette;
    reader.dataOffset = (uint64_t)ASCA_HEADER_SIZE + (hasPalette ? (uint64_t)ASCA_PALETTE_SIZE : 0u);

    if((uint64_t)hdr->frameCount > (UINT64_MAX - reader.dataOffset) / reader.frameStride){
        fprintf(stderr, "Error: .asca total byte size overflows bounds in '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    uint64_t expectedSize = reader.dataOffset + (uint64_t)hdr->frameCount * reader.frameStride;

    if(fseek(reader.fp, 0, SEEK_END) != 0){
        fprintf(stderr, "Error: Failed to determine file size for '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    long actualSize = ftell(reader.fp);
    if(actualSize < 0 || (uint64_t)actualSize != expectedSize){
        fprintf(stderr, "Error: Corrupt or truncated .asca file '%s' (expected %" PRIu64 " bytes, got %ld).\n",
                path, expectedSize, actualSize);
        status = APP_ERR_IO;
        goto cleanup;
    }

    if(fseek(reader.fp, (long)ASCA_HEADER_SIZE, SEEK_SET) != 0){
        fprintf(stderr, "Error: Failed to seek into '%s'.\n", path);
        status = APP_ERR_IO;
        goto cleanup;
    }

    if(hasPalette){
        if(fread(reader.customPalette, 1, ASCA_PALETTE_SIZE, reader.fp) != ASCA_PALETTE_SIZE){
            fprintf(stderr, "Error: Failed to read custom palette from '%s'.\n", path);
            status = APP_ERR_IO;
            goto cleanup;
        }
    }

    reader.ioBufSize = (size_t)reader.frameStride;
    reader.ioBuf = (uint8_t *)malloc(reader.ioBufSize);
    if(!reader.ioBuf){
        fprintf(stderr, "Error: Failed to allocate .asca read buffer.\n");
        status = APP_ERR_MEM;
        goto cleanup;
    }

    reader.currentFrame = 0;

    *outReader = reader;
    reader.fp = NULL;
    reader.ioBuf = NULL;

cleanup:
    ascaReaderClose(&reader);
    return status;
}

AppStatus ascaReaderSeekFrame(AscaReader *reader, uint32_t frameIndex){
    if(!reader || !reader->fp){
        return APP_ERR_CLI;
    }
    if(frameIndex >= reader->header.frameCount){
        fprintf(stderr, "Error: Frame index %u out of range (total frames: %u).\n",
                frameIndex, reader->header.frameCount);
        return APP_ERR_CLI;
    }

    uint64_t offset = reader->dataOffset + (uint64_t)frameIndex * reader->frameStride;
    if(offset > (uint64_t)LONG_MAX){
        fprintf(stderr, "Error: Frame %u offset exceeds platform seek limit.\n", frameIndex);
        return APP_ERR_IO;
    }

    if(fseek(reader->fp, (long)offset, SEEK_SET) != 0){
        fprintf(stderr, "Error: Failed to seek to .asca frame %u.\n", frameIndex);
        return APP_ERR_IO;
    }

    reader->currentFrame = frameIndex;
    return APP_OK;
}

AppStatus ascaReaderReadFrame(AscaReader *reader, AsciiFrame *outFrame){
    if(!reader || !reader->fp || !reader->ioBuf || !outFrame){
        return APP_ERR_CLI;
    }

    memset(outFrame, 0, sizeof(*outFrame));

    if(reader->currentFrame >= reader->header.frameCount){
        return APP_ERR_IO;
    }

    if(fread(reader->ioBuf, 1, reader->ioBufSize, reader->fp) != reader->ioBufSize){
        fprintf(stderr, "Error: Unexpected EOF while reading .asca frame %u.\n",
                reader->currentFrame);
        return APP_ERR_IO;
    }

    uint16_t delayMs = readU16Le(reader->ioBuf + 0);
    uint16_t frameFlags = readU16Le(reader->ioBuf + 2);
    if(frameFlags != 0){
        fprintf(stderr, "Error: Unsupported .asca frame flags (0x%04X) in frame %u.\n",
                frameFlags, reader->currentFrame);
        return APP_ERR_IO;
    }

    uint8_t bpp = ascaHeaderBpp(&reader->header);
    AsciiFrame frame = {0};
    AppStatus status = asciiAllocFrame(reader->header.width, reader->header.height, bpp, &frame);
    if(status != APP_OK){
        return status;
    }

    frame.delayMs = delayMs;

    const uint8_t *src = reader->ioBuf + ASCA_FRAME_HEADER_SIZE;
    size_t totalCells = (size_t)frame.width * (size_t)frame.height;

    if(bpp == 24){
        for(size_t i = 0; i < totalCells; i++){
            frame.cells[i].ch = src[0];
            frame.cells[i].r = src[1];
            frame.cells[i].g = src[2];
            frame.cells[i].b = src[3];
            frame.cells[i].colorIndex = 0;
            src += 4;
        }
    }
    else{
        for(size_t i = 0; i < totalCells; i++){
            uint8_t idx = src[1];
            frame.cells[i].ch = src[0];
            frame.cells[i].colorIndex = idx;

            if(reader->hasCustomPalette){
                frame.cells[i].r = reader->customPalette[(size_t)idx * 3u + 0u];
                frame.cells[i].g = reader->customPalette[(size_t)idx * 3u + 1u];
                frame.cells[i].b = reader->customPalette[(size_t)idx * 3u + 2u];
            }
            else{
                uint8_t rgb[3];
                asciiXterm256ToRgb(idx, rgb);
                frame.cells[i].r = rgb[0];
                frame.cells[i].g = rgb[1];
                frame.cells[i].b = rgb[2];
            }
            src += 2;
        }
    }

    reader->currentFrame++;
    *outFrame = frame;
    return APP_OK;
}

void ascaReaderClose(AscaReader *reader){
    if(!reader){
        return;
    }

    if(reader->fp){
        fclose(reader->fp);
        reader->fp = NULL;
    }
    free(reader->ioBuf);
    reader->ioBuf = NULL;
    reader->ioBufSize = 0;
    reader->currentFrame = 0;
}

AppStatus ascaInspectFile(const char *path){
    AscaReader reader = {0};
    AppStatus status = ascaReaderOpen(path, &reader);
    if(status != APP_OK){
        return status;
    }

    const AscaHeader *hdr = &reader.header;
    uint8_t bpp = ascaHeaderBpp(hdr);
    uint64_t totalBytes = reader.dataOffset + (uint64_t)hdr->frameCount * reader.frameStride;

    printf("ASCA File:    %s\n", path);
    printf("  Version:    %u\n", hdr->version);
    printf("  Mode:       %s\n", ascaHeaderIsAnimated(hdr) ? "animated" : "static");
    printf("  Grid:       %ux%u cells\n", hdr->width, hdr->height);
    printf("  Frames:     %u\n", hdr->frameCount);
    printf("  FPS:        %.2f\n", (double)hdr->fpsX100 / 100.0);
    printf("  Color:      %u-bit (%s)\n", bpp,
           bpp == 24 ? "RGB888 truecolor"
                     : (reader.hasCustomPalette ? "custom 256 palette" : "xterm-256"));
    printf("  Background: #%02X%02X%02X\n", hdr->bgRgb[0], hdr->bgRgb[1], hdr->bgRgb[2]);
    printf("  Font Hint:  %s\n", hdr->fontHint == ASCA_FONT_HINT_8X8 ? "8x8 (1:1)" : "8x16 (2:1)");
    printf("  Stride:     %" PRIu64 " bytes/frame\n", reader.frameStride);
    printf("  Integrity:  OK (%" PRIu64 " bytes verified)\n", totalBytes);

    ascaReaderClose(&reader);
    return APP_OK;
}