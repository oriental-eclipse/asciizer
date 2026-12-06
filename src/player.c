#include "player.h"
#include "asca_format.h"
#include "platform.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct{
    char *data;
    size_t len;
    size_t cap;
} FrameAnsiBuf;

static void bufAppendBytes(FrameAnsiBuf *buf, const char *src, size_t count){
    if(buf->len + count > buf->cap){
        return;
    }
    memcpy(buf->data + buf->len, src, count);
    buf->len += count;
}

static void bufAppendChar(FrameAnsiBuf *buf, char ch){
    if(buf->len + 1u > buf->cap){
        return;
    }
    buf->data[buf->len++] = ch;
}

static void bufAppendU8(FrameAnsiBuf *buf, uint8_t val){
    if(val >= 100u){
        bufAppendChar(buf, (char)('0' + (val / 100u)));
        bufAppendChar(buf, (char)('0' + ((val / 10u) % 10u)));
        bufAppendChar(buf, (char)('0' + (val % 10u)));
    }
    else if(val >= 10u){
        bufAppendChar(buf, (char)('0' + (val / 10u)));
        bufAppendChar(buf, (char)('0' + (val % 10u)));
    }
    else{
        bufAppendChar(buf, (char)('0' + val));
    }
}

static void buildFrameAnsi(const AsciiFrame *frame, uint16_t renderW, uint16_t renderH,
                           const uint8_t bgRgb[3], bool cursorHomeMode,
                           bool hasCustomPalette, FrameAnsiBuf *outBuf){
    outBuf->len = 0;

    if(cursorHomeMode){
        bufAppendBytes(outBuf, "\x1b[H", 3u);
    }

    if(bgRgb && (bgRgb[0] != 0 || bgRgb[1] != 0 || bgRgb[2] != 0)){
        bufAppendBytes(outBuf, "\x1b[48;2;", 7u);
        bufAppendU8(outBuf, bgRgb[0]);
        bufAppendChar(outBuf, ';');
        bufAppendU8(outBuf, bgRgb[1]);
        bufAppendChar(outBuf, ';');
        bufAppendU8(outBuf, bgRgb[2]);
        bufAppendChar(outBuf, 'm');
    }

    bool useTruecolorAnsi = (frame->bpp == 24u) || hasCustomPalette;
    bool hasLastColor = false;
    uint8_t lastR = 0;
    uint8_t lastG = 0;
    uint8_t lastB = 0;
    uint8_t lastIdx = 0;

    for(uint16_t y = 0; y < renderH; y++){
        size_t rowOffset = (size_t)y * (size_t)frame->width;

        for(uint16_t x = 0; x < renderW; x++){
            const AsciiCell *cell = &frame->cells[rowOffset + x];

            if(useTruecolorAnsi){
                if(!hasLastColor || cell->r != lastR || cell->g != lastG || cell->b != lastB){
                    bufAppendBytes(outBuf, "\x1b[38;2;", 7u);
                    bufAppendU8(outBuf, cell->r);
                    bufAppendChar(outBuf, ';');
                    bufAppendU8(outBuf, cell->g);
                    bufAppendChar(outBuf, ';');
                    bufAppendU8(outBuf, cell->b);
                    bufAppendChar(outBuf, 'm');

                    lastR = cell->r;
                    lastG = cell->g;
                    lastB = cell->b;
                    hasLastColor = true;
                }
            }
            else{
                if(!hasLastColor || cell->colorIndex != lastIdx){
                    bufAppendBytes(outBuf, "\x1b[38;5;", 7u);
                    bufAppendU8(outBuf, cell->colorIndex);
                    bufAppendChar(outBuf, 'm');

                    lastIdx = cell->colorIndex;
                    hasLastColor = true;
                }
            }

            uint8_t ch = cell->ch;
            if(ch < 0x20u || ch > 0x7Eu){
                ch = (uint8_t)' ';
            }
            bufAppendChar(outBuf, (char)ch);
        }

        if(!cursorHomeMode){
            if(y + 1u < renderH){
                bufAppendChar(outBuf, '\n');
            }
            else{
                bufAppendBytes(outBuf, "\x1b[0m\n", 5u);
            }
        }
        else if(y + 1u < renderH){
            bufAppendChar(outBuf, '\n');
        }
    }
}

static uint16_t computeDisplayDelayMs(const AscaHeader *hdr, uint16_t frameDelayMs,
                                      float overrideFps, bool hasOverrideFps){
    if(hasOverrideFps && overrideFps > 0.0f){
        double ms = (1000.0 / (double)overrideFps) + 0.5;
        if(ms < 1.0){
            return 1u;
        }
        if(ms > (double)UINT16_MAX){
            return UINT16_MAX;
        }
        return (uint16_t)ms;
    }

    return ascaResolveFrameDelayMs(hdr, frameDelayMs);
}

AppStatus playerPlayAsca(const char *path, int loopCount, float overrideFps,
                         bool hasOverrideFps, int argc, char *const argv[]){
    if(!path || loopCount < 0){
        return APP_ERR_CLI;
    }

    AscaReader reader = {0};
    AsciiFrame frame = {0};
    FrameAnsiBuf ansiBuf = {0};
    PlatformTermState termState = {0};
    bool termInitialized = false;
    bool altScreenActive = false;
    bool cursorHidden = false;
    bool timerActive = false;
    AppStatus status = APP_OK;

    status = ascaReaderOpen(path, &reader);
    if(status != APP_OK){
        goto cleanup;
    }

    const AscaHeader *hdr = &reader.header;
    bool isAnimated = ascaHeaderIsAnimated(hdr) && (hdr->frameCount > 1u);

    platformTermInit(&termState);
    termInitialized = true;

    bool isPopupChild = platformIsPopupChild();
    const char *inlineEnv = getenv("ASCIIZER_INLINE");
    bool forceInline = (inlineEnv != NULL && inlineEnv[0] == '1');

    if(termState.isTty && !isPopupChild && !forceInline && argc > 0 && argv){
        if(platformSpawnDisplayWindow(argc, argv, hdr->width, hdr->height)){
            goto cleanup;
        }
    }

    if(isPopupChild && termState.isTty){
        (void)platformTermConfigurePopup(hdr->width, hdr->height, path);
    }

    uint16_t renderW = hdr->width;
    uint16_t renderH = hdr->height;
    uint16_t termCols = 0;
    uint16_t termRows = 0;

    if(termState.isTty && platformTermSize(&termCols, &termRows)){
        if(isAnimated || isPopupChild){
            if(renderW > termCols){
                renderW = termCols;
            }
            if(renderH > termRows){
                renderH = termRows;
            }
        }
        else if(hdr->width > termCols){
            fprintf(stderr, "Warning: ASCII width (%u) exceeds terminal width (%u); lines may wrap.\n",
                    hdr->width, termCols);
        }
    }

    size_t cellCount = (size_t)renderW * (size_t)renderH;
    if(cellCount > (SIZE_MAX - 256u) / 24u){
        fprintf(stderr, "Error: Display buffer size overflows memory bounds.\n");
        status = APP_ERR_MEM;
        goto cleanup;
    }

    ansiBuf.cap = cellCount * 24u + (size_t)renderH * 2u + 128u;
    ansiBuf.data = (char *)malloc(ansiBuf.cap);
    if(!ansiBuf.data){
        fprintf(stderr, "Error: Failed to allocate terminal frame buffer.\n");
        status = APP_ERR_MEM;
        goto cleanup;
    }

    if(!isAnimated){
        status = ascaReaderReadFrame(&reader, &frame);
        if(status != APP_OK){
            goto cleanup;
        }

        if(isPopupChild && termState.isTty){
            platformResetStop();
            platformInstallSigint();
            fputs("\x1b[?25l\x1b[2J", stdout);
            cursorHidden = true;

            buildFrameAnsi(&frame, renderW, renderH, hdr->bgRgb, true,
                           reader.hasCustomPalette, &ansiBuf);
            if(fwrite(ansiBuf.data, 1u, ansiBuf.len, stdout) != ansiBuf.len || fflush(stdout) != 0){
                status = APP_ERR_IO;
                goto cleanup;
            }

            platformTermSetTitle("asciizer - Press any key to close");
            platformWaitKey();
        }
        else{
            buildFrameAnsi(&frame, renderW, renderH, hdr->bgRgb, false,
                           reader.hasCustomPalette, &ansiBuf);
            if(fwrite(ansiBuf.data, 1u, ansiBuf.len, stdout) != ansiBuf.len || fflush(stdout) != 0){
                status = APP_ERR_IO;
            }
        }
        goto cleanup;
    }

    platformResetStop();
    platformInstallSigint();
    platformTimerBegin();
    timerActive = true;

    if(termState.isTty){
        if(!isPopupChild){
            fputs("\x1b[?1049h\x1b[?25l", stdout);
            altScreenActive = true;
        }
        else{
            fputs("\x1b[?25l\x1b[2J", stdout);
        }
        cursorHidden = true;
        fflush(stdout);
    }

    uint32_t completedLoops = 0;

    while(!platformStopRequested()){
        uint64_t frameStart = platformNowMs();

        asciiFreeFrame(&frame);
        status = ascaReaderReadFrame(&reader, &frame);
        if(status != APP_OK){
            goto cleanup;
        }

        uint16_t delayMs = computeDisplayDelayMs(hdr, frame.delayMs, overrideFps, hasOverrideFps);

        buildFrameAnsi(&frame, renderW, renderH, hdr->bgRgb, true,
                       reader.hasCustomPalette, &ansiBuf);
        if(fwrite(ansiBuf.data, 1u, ansiBuf.len, stdout) != ansiBuf.len || fflush(stdout) != 0){
            status = APP_ERR_IO;
            goto cleanup;
        }

        uint64_t elapsed = platformNowMs() - frameStart;
        if(elapsed < (uint64_t)delayMs){
            platformSleepMs((uint64_t)delayMs - elapsed);
        }

        if(platformStopRequested()){
            status = (AppStatus)5;
            break;
        }

        if(reader.currentFrame >= hdr->frameCount){
            completedLoops++;
            if(loopCount > 0 && completedLoops >= (uint32_t)loopCount){
                break;
            }

            status = ascaReaderSeekFrame(&reader, 0u);
            if(status != APP_OK){
                goto cleanup;
            }
        }
    }

    if(platformStopRequested() && status == APP_OK){
        status = (AppStatus)5;
    }
    else if(isPopupChild && termState.isTty && status == APP_OK){
        platformTermSetTitle("asciizer - Done (press any key to close)");
        platformWaitKey();
    }

cleanup:
    if(altScreenActive){
        fputs("\x1b[0m\x1b[?25h\x1b[?1049l", stdout);
        fflush(stdout);
    }
    else if(cursorHidden){
        fputs("\x1b[0m\x1b[?25h", stdout);
        fflush(stdout);
    }
    if(timerActive){
        platformTimerEnd();
    }
    if(termInitialized){
        platformTermRestore(&termState);
    }
    free(ansiBuf.data);
    asciiFreeFrame(&frame);
    ascaReaderClose(&reader);
    return status;
}