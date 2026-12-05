#ifndef CLI_H
#define CLI_H

#include <stdbool.h>
#include <stdint.h>

#define DEFAULT_WIDTH 80
#define MAX_GRID_DIM 4096
#define DEFAULT_FPS 15.0f
#define DEFAULT_BPP 24
#define DEFAULT_EDGE_THRESHOLD 4.0f
#define DEFAULT_CHAR_RATIO 2.0f
#define DEFAULT_CHARSET " .-=+*x#$&X@"
#define DEFAULT_LOOP_COUNT 1

typedef enum{
    APP_OK = 0,
    APP_ERR_CLI = 1,
    APP_ERR_IO = 2,
    APP_ERR_MEM = 3,
    APP_ERR_TOOL = 4,
    APP_ERR_INTERRUPT = 5
} AppStatus;

typedef enum{
    MODE_NONE = 0,
    MODE_CONVERT,
    MODE_DISPLAY,
    MODE_INSPECT,
    MODE_HELP
} CliMode;

typedef enum{
    INPUT_UNKNOWN = 0,
    INPUT_IMAGE,
    INPUT_GIF,
    INPUT_MP4,
    INPUT_ASCA
} InputFormat;

typedef enum{
    FORMAT_AUTO = 0,
    FORMAT_ASCA,
    FORMAT_BMP,
    FORMAT_GIF
} OutputFormat;

typedef struct{
    CliMode mode;

    const char *inputPath;
    const char *outputPath;

    InputFormat inputFormat;
    OutputFormat outputFormat;

    uint16_t width;
    uint16_t height;
    float scale;

    bool widthSet;
    bool heightSet;
    bool scaleSet;

    float fps;
    bool fpsSet;

    uint8_t bpp;
    float edgeThreshold;
    float charRatio;

    uint8_t bgRgb[3];
    const char *charset;

    uint32_t frameIndex;
    bool frameSet;

    int loopCount;
} CliConfig;

void cliInitDefaults(CliConfig *config);
AppStatus cliParseArgs(int argc, char* argv[], CliConfig *config);
void cliPrintUsage(const char *progName);
const char *cliOutputFormatName(OutputFormat format);

#endif