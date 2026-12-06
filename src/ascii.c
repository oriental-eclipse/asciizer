#include "ascii.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ASCA_PI 3.14159265358979323846f

static const uint8_t XTERM_CUBE_LEVELS[6] = {0, 95, 135, 175, 215, 255};

static const uint8_t XTERM_BASE16[16][3] = {
    {  0,   0,   0}, {128,   0,   0}, {  0, 128,   0}, {128, 128,   0},
    {  0,   0, 128}, {128,   0, 128}, {  0, 128, 128}, {192, 192, 192},
    {128, 128, 128}, {255,   0,   0}, {  0, 255,   0}, {255, 255,   0},
    {  0,   0, 255}, {255,   0, 255}, {  0, 255, 255}, {255, 255, 255}
};

AppStatus asciiAllocFrame(uint16_t width, uint16_t height, uint8_t bpp, AsciiFrame *outFrame){
    if(!outFrame || width == 0 || height == 0 || (bpp != 8 && bpp != 24)){
        return APP_ERR_CLI;
    }

    outFrame->width = 0;
    outFrame->height = 0;
    outFrame->bpp = 0;
    outFrame->delayMs = 0;
    outFrame->cells = NULL;

    size_t cellCount = (size_t)width * (size_t)height;
    if(cellCount > SIZE_MAX / sizeof(AsciiCell)){
        fprintf(stderr, "Error: ASCII frame %ux%u overflows memory bounds.\n", width, height);
        return APP_ERR_MEM;
    }

    AsciiCell *cells = (AsciiCell *)calloc(cellCount, sizeof(AsciiCell));
    if(!cells){
        fprintf(stderr, "Error: Failed to allocate ASCII frame (%ux%u).\n", width, height);
        return APP_ERR_MEM;
    }

    outFrame->width = width;
    outFrame->height = height;
    outFrame->bpp = bpp;
    outFrame->cells = cells;
    return APP_OK;
}

void asciiFreeFrame(AsciiFrame *frame){
    if(!frame){
        return;
    }

    free(frame->cells);
    frame->cells = NULL;
    frame->width = 0;
    frame->height = 0;
    frame->bpp = 0;
    frame->delayMs = 0;
}

void asciiXterm256ToRgb(uint8_t index, uint8_t outRgb[3]){
    if(!outRgb){
        return;
    }

    if(index < 16){
        outRgb[0] = XTERM_BASE16[index][0];
        outRgb[1] = XTERM_BASE16[index][1];
        outRgb[2] = XTERM_BASE16[index][2];
    }
    else if(index < 232){
        uint8_t cube = (uint8_t)(index - 16);
        outRgb[0] = XTERM_CUBE_LEVELS[cube / 36];
        outRgb[1] = XTERM_CUBE_LEVELS[(cube / 6) % 6];
        outRgb[2] = XTERM_CUBE_LEVELS[cube % 6];
    }
    else{
        uint8_t gray = (uint8_t)(8 + (index - 232) * 10);
        outRgb[0] = gray;
        outRgb[1] = gray;
        outRgb[2] = gray;
    }
}

static uint8_t nearestCubeIndex(uint8_t val){
    if(val < 48){
        return 0;
    }
    if(val < 115){
        return 1;
    }
    if(val < 155){
        return 2;
    }
    if(val < 195){
        return 3;
    }
    if(val < 235){
        return 4;
    }
    return 5;
}

static int rgbDistSq(uint8_t r1, uint8_t g1, uint8_t b1,
                     uint8_t r2, uint8_t g2, uint8_t b2){
    int dr = (int)r1 - (int)r2;
    int dg = (int)g1 - (int)g2;
    int db = (int)b1 - (int)b2;
    return dr * dr + dg * dg + db * db;
}

uint8_t asciiRgbToXterm256(uint8_t r, uint8_t g, uint8_t b){
    uint8_t cr = nearestCubeIndex(r);
    uint8_t cg = nearestCubeIndex(g);
    uint8_t cb = nearestCubeIndex(b);

    uint8_t cubeIdx = (uint8_t)(16 + 36 * cr + 6 * cg + cb);
    int cubeDist = rgbDistSq(r, g, b,
                             XTERM_CUBE_LEVELS[cr],
                             XTERM_CUBE_LEVELS[cg],
                             XTERM_CUBE_LEVELS[cb]);

    int sum = (int)r + (int)g + (int)b;
    int grayStep = 0;
    if(sum > 24){
        grayStep = (sum - 24 + 15) / 30;
        if(grayStep > 23){
            grayStep = 23;
        }
    }

    uint8_t grayIdx = (uint8_t)(232 + grayStep);
    uint8_t grayVal = (uint8_t)(8 + grayStep * 10);
    int grayDist = rgbDistSq(r, g, b, grayVal, grayVal, grayVal);

    return (grayDist < cubeDist) ? grayIdx : cubeIdx;
}

typedef struct{
    float h;
    float s;
    float v;
} HsvColor;

static HsvColor rgbToHsv(uint8_t r, uint8_t g, uint8_t b){
    float rf = (float)r / 255.0f;
    float gf = (float)g / 255.0f;
    float bf = (float)b / 255.0f;

    float maxC = rf;
    if(gf > maxC){
        maxC = gf;
    }
    if(bf > maxC){
        maxC = bf;
    }

    float minC = rf;
    if(gf < minC){
        minC = gf;
    }
    if(bf < minC){
        minC = bf;
    }

    float delta = maxC - minC;
    HsvColor hsv = {0.0f, 0.0f, maxC};

    if(maxC > 0.0f){
        hsv.s = delta / maxC;
    }

    if(delta > 1e-6f){
        if(maxC == rf){
            hsv.h = 60.0f * ((gf - bf) / delta);
            if(hsv.h < 0.0f){
                hsv.h += 360.0f;
            }
        }
        else if(maxC == gf){
            hsv.h = 60.0f * (((bf - rf) / delta) + 2.0f);
        }
        else{
            hsv.h = 60.0f * (((rf - gf) / delta) + 4.0f);
        }
    }

    return hsv;
}

static uint8_t floatToByte(float val){
    if(val <= 0.0f){
        return 0;
    }
    if(val >= 1.0f){
        return 255;
    }

    return (uint8_t)(val * 255.0f + 0.5f);
}

static void hsvToRgb(float h, float s, float v, uint8_t outRgb[3]){
    if(h < 0.0f || h >= 360.0f){
        h = fmodf(h, 360.0f);
        if(h < 0.0f){
            h += 360.0f;
        }
    }

    float c = v * s;
    float sector = h / 60.0f;
    float x = c * (1.0f - fabsf(fmodf(sector, 2.0f) - 1.0f));
    float m = v - c;

    float r1 = 0.0f;
    float g1 = 0.0f;
    float b1 = 0.0f;

    int sextant = (int)sector;
    switch(sextant){
        case 0:  r1 = c; g1 = x; b1 = 0.0f; break;
        case 1:  r1 = x; g1 = c; b1 = 0.0f; break;
        case 2:  r1 = 0.0f; g1 = c; b1 = x; break;
        case 3:  r1 = 0.0f; g1 = x; b1 = c; break;
        case 4:  r1 = x; g1 = 0.0f; b1 = c; break;
        default: r1 = c; g1 = 0.0f; b1 = x; break;
    }

    outRgb[0] = floatToByte(r1 + m);
    outRgb[1] = floatToByte(g1 + m);
    outRgb[2] = floatToByte(b1 + m);
}

static uint8_t selectBrightnessChar(float brightness, const char *charset, size_t charsetLen){
    if(brightness <= 0.0f){
        return (uint8_t)charset[0];
    }
    if(brightness >= 1.0f){
        return (uint8_t)charset[charsetLen - 1];
    }

    size_t idx = (size_t)(brightness * (float)(charsetLen - 1) + 0.5f);
    if(idx >= charsetLen){
        idx = charsetLen - 1;
    }

    return (uint8_t)charset[idx];
}

static uint8_t selectEdgeChar(float gx, float gy){
    float deg = atan2f(gy, gx) * (180.0f / ASCA_PI);
    if(deg < 0.0f){
        deg += 180.0f;
    }

    if(deg < 22.5f || deg >= 157.5f){
        return (uint8_t)'|';
    }
    if(deg < 67.5f){
        return (uint8_t)'/';
    }
    if(deg < 112.5f){
        return (uint8_t)'_';
    }

    return (uint8_t)'\\';
}

AppStatus asciiConvertFrame(const RgbImage *scaledRgb, const CliConfig *config,
                            uint16_t delayMs, AsciiFrame *outFrame){
    if(!scaledRgb || !scaledRgb->data || !config || !config->charset || !outFrame){
        return APP_ERR_CLI;
    }
    if(scaledRgb->width == 0 || scaledRgb->height == 0 ||
       scaledRgb->width > UINT16_MAX || scaledRgb->height > UINT16_MAX){
        return APP_ERR_CLI;
    }

    size_t charsetLen = strlen(config->charset);
    if(charsetLen < 2){
        return APP_ERR_CLI;
    }

    memset(outFrame, 0, sizeof(*outFrame));

    GrayImage gray = {0};
    SobelMap sobel = {0};
    AsciiFrame frame = {0};
    AppStatus status = APP_OK;

    status = imageToGrayscale(scaledRgb, &gray);
    if(status != APP_OK){
        goto cleanup;
    }

    bool useEdges = (config->edgeThreshold < 4.0f);
    float threshSq = config->edgeThreshold * config->edgeThreshold;

    if(useEdges){
        status = imageComputeSobel(&gray, &sobel);
        if(status != APP_OK){
            goto cleanup;
        }
    }

    status = asciiAllocFrame((uint16_t)scaledRgb->width,
                             (uint16_t)scaledRgb->height,
                             config->bpp, &frame);
    if(status != APP_OK){
        goto cleanup;
    }

    frame.delayMs = delayMs;

    size_t totalCells = (size_t)frame.width * (size_t)frame.height;

    for(size_t i = 0; i < totalCells; i++){
        uint8_t srcR = scaledRgb->data[i * 3 + 0];
        uint8_t srcG = scaledRgb->data[i * 3 + 1];
        uint8_t srcB = scaledRgb->data[i * 3 + 2];

        uint8_t ch = 0;
        bool isEdge = false;

        if(useEdges){
            float gx = sobel.gx[i];
            float gy = sobel.gy[i];
            if((gx * gx + gy * gy) >= threshSq){
                ch = selectEdgeChar(gx, gy);
                isEdge = true;
            }
        }

        if(!isEdge){
            ch = selectBrightnessChar(gray.data[i], config->charset, charsetLen);
        }

        HsvColor hsv = rgbToHsv(srcR, srcG, srcB);
        uint8_t rgb[3] = {0, 0, 0};

        if(hsv.v > 0.0f){
            hsvToRgb(hsv.h, hsv.s, 1.0f, rgb);
        }

        frame.cells[i].ch = ch;

        if(config->bpp == 8){
            uint8_t idx = asciiRgbToXterm256(rgb[0], rgb[1], rgb[2]);
            frame.cells[i].colorIndex = idx;
            asciiXterm256ToRgb(idx, rgb);
            frame.cells[i].r = rgb[0];
            frame.cells[i].g = rgb[1];
            frame.cells[i].b = rgb[2];
        }
        else{
            frame.cells[i].r = rgb[0];
            frame.cells[i].g = rgb[1];
            frame.cells[i].b = rgb[2];
            frame.cells[i].colorIndex = 0;
        }
    }

    *outFrame = frame;
    frame.cells = NULL;

cleanup:
    asciiFreeFrame(&frame);
    imageFreeSobel(&sobel);
    imageFreeGray(&gray);
    return status;
}

