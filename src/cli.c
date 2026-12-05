#include "cli.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void cliInitDefaults(CliConfig *config){
    if(!config){
        return;
    }

    memset(config, 0, sizeof(*config));

    config->mode = MODE_NONE;
    config->inputFormat = INPUT_UNKNOWN;
    config->outputFormat = FORMAT_AUTO;
    config->width = DEFAULT_WIDTH;
    config->fps = DEFAULT_FPS;
    config->bpp = DEFAULT_BPP;
    config->edgeThreshold = DEFAULT_EDGE_THRESHOLD;
    config->charRatio = DEFAULT_CHAR_RATIO;
    config->charset = DEFAULT_CHARSET;
    config->loopCount = DEFAULT_LOOP_COUNT;
}

const char *cliOutputFormatName(OutputFormat format){
    switch(format){
        case FORMAT_ASCA: return "asca";
        case FORMAT_BMP: return "bmp";
        case FORMAT_GIF: return "gif";
        case FORMAT_AUTO:
        default: return "auto";
    }
}

void cliPrintUsage(const char *progName){
    const char *name = (progName && progName[0] != '\0') ? progName : "asciizer";

    printf("Usage:\n");
    printf("  %s -i <input> -o <output> [OPTIONS]\n", name);
    printf("  %s -d <file.asca> [DISPLAY OPTIONS]\n", name);
    printf("  %s --inspect <file.asca>\n", name);
    printf("  %s --help | -?\n\n", name);

    printf("Modes:\n");
    printf("  -i, --input <path>        Input media (.jpg, .png, .gif, .mp4, .asca)\n");
    printf("  -o, --output <path>       Output path (.asca, .bmp, .gif)\n");
    printf("  -d, --display <path>      Display/play an .asca file in the terminal\n");
    printf("  --inspect <path>          Validate and print .asca header metadata\n");
    printf("  --help, -?                Show this help message and exit\n\n");

    printf("Convert Options:\n");
    printf("  -f, --format <fmt>        Override output format: asca | bmp | gif\n");
    printf("  -w, --width <1..4096>     Target ASCII columns (default: %d)\n", DEFAULT_WIDTH);
    printf("  -h, --height <1..4096>    Target ASCII rows (default: auto)\n");
    printf("  -s, --scale <0.001..1.0>  Downscale factor (exclusive with -w/-h)\n");
    printf("  -r, --fps <0.1..120.0>    Sampling or playback FPS (default: %.1f)\n", DEFAULT_FPS);
    printf("  -b, --bpp <8|24>          Color depth: 8 (xterm-256) or 24 (RGB) (default: %d)\n", DEFAULT_BPP);
    printf("  -e, --edge <0.0..4.0>     Sobel edge threshold; >= 4.0 disables (default: %.1f)\n", DEFAULT_EDGE_THRESHOLD);
    printf("  -c, --char-ratio <r>      Char height/width ratio 0.25..4.0 (default: %.1f)\n", DEFAULT_CHAR_RATIO);
    printf("  --bg <RRGGBB>             Hex background color (default: 000000)\n");
    printf("  --charset <string>        Brightness-ordered ASCII ramp (min 2 printable chars)\n");
    printf("  --frame <index>           0-based frame index for animated -> .bmp export\n\n");

    printf("Display Options:\n");
    printf("  -r, --fps <0.1..120.0>    Override animated playback FPS\n");
    printf("  --loop <count>            Playback loops; 0 = infinite (default: %d)\n", DEFAULT_LOOP_COUNT);
}

static bool strEqualsIgnoreCase(const char *a, const char *b){
    if(!a || !b){
        return false;
    }

    while(*a != '\0' && *b != '\0'){
        if(tolower((unsigned char)*a) != tolower((unsigned char)*b)){
            return false;
        }
        a++;
        b++;
    }

    return *a == '\0' && *b == '\0';
}

static OutputFormat detectOutputFormatFromPath(const char *path){
    if(!path){
        return FORMAT_AUTO;
    }

    const char *slashFwd = strrchr(path, '/');
    const char *slashBack = strrchr(path, '\\');
    const char *baseName = path;

    if(slashFwd && slashFwd + 1 > baseName){
        baseName = slashFwd + 1;
    }
    if(slashBack && slashBack + 1 > baseName){
        baseName = slashBack + 1;
    }

    const char *dot = strrchr(baseName, '.');
    if(!dot || dot == baseName){
        return FORMAT_AUTO;
    }

    const char *ext = dot + 1;
    if(strEqualsIgnoreCase(ext, "asca")){
        return FORMAT_ASCA;
    }
    if(strEqualsIgnoreCase(ext, "bmp")){
        return FORMAT_BMP;
    }
    if(strEqualsIgnoreCase(ext, "gif")){
        return FORMAT_GIF;
    }

    return FORMAT_AUTO;
}

static bool parseLongLongRange(const char *str, long long minVal, long long maxVal, long long *outVal){
    if(!str || !outVal || str[0] == '\0' || isspace((unsigned char)str[0])){
        return false;
    }

    errno = 0;
    char *endPtr = NULL;
    long long val = strtoll(str, &endPtr, 10);

    if(errno != 0 || endPtr == str || *endPtr != '\0'){
        return false;
    }
    if(val < minVal || val > maxVal){
        return false;
    }

    *outVal = val;
    return true;
}

static bool parseFloatRange(const char *str, float minVal, float maxVal, float *outVal){
    if(!str || !outVal || str[0] == '\0' || isspace((unsigned char)str[0])){
        return false;
    }

    errno = 0;
    char *endPtr = NULL;
    double val = strtod(str, &endPtr);

    if(errno != 0 || endPtr == str || *endPtr != '\0' || !isfinite(val)){
        return false;
    }
    if(val < (double)minVal || val > (double)maxVal){
        return false;
    }

    *outVal = (float)val;
    return true;
}

static int hexDigitValue(char c){
    if(c >= '0' && c <= '9'){
        return c - '0';
    }
    if(c >= 'a' && c <= 'f'){
        return 10 + (c - 'a');
    }
    if(c >= 'A' && c <= 'F'){
        return 10 + (c - 'A');
    }
    return -1;
}

static bool parseHexColor(const char *str, uint8_t outRgb[3]){
    if(!str || !outRgb || strlen(str) != 6){
        return false;
    }

    for(int i = 0; i < 3; i++){
        int hi = hexDigitValue(str[i * 2]);
        int lo = hexDigitValue(str[i * 2 + 1]);

        if(hi < 0 || lo < 0){
            return false;
        }
        outRgb[i] = (uint8_t)((hi << 4) | lo);
    }

    return true;
}

static bool isValidCharset(const char *str){
    if(!str){
        return false;
    }

    size_t len = 0;
    while(str[len] != '\0'){
        unsigned char ch = (unsigned char)str[len];
        if(ch < 0x20 || ch > 0x7E){
            return false;
        }
        len++;
    }

    return len >= 2;
}

static bool parseOutputFormat(const char *str, OutputFormat *outFormat){
    if(!str || !outFormat){
        return false;
    }

    if(strEqualsIgnoreCase(str, "asca")){
        *outFormat = FORMAT_ASCA;
        return true;
    }
    if(strEqualsIgnoreCase(str, "bmp")){
        *outFormat = FORMAT_BMP;
        return true;
    }
    if(strEqualsIgnoreCase(str, "gif")){
        *outFormat = FORMAT_GIF;
        return true;
    }

    return false;
}

static InputFormat detectInputFormatFromPath(const char *path){
    if(!path){
        return INPUT_UNKNOWN;
    }

    const char *slashFwd = strrchr(path, '/');
    const char *slashBack = strrchr(path, '\\');
    const char *baseName = path;

    if(slashFwd && slashFwd + 1 > baseName){
        baseName = slashFwd + 1;
    }
    if(slashBack && slashBack + 1 > baseName){
        baseName = slashBack + 1;
    }

    const char *dot = strrchr(baseName, '.');
    if(!dot || dot == baseName){
        return INPUT_UNKNOWN;
    }

    const char *ext = dot + 1;
    if(strEqualsIgnoreCase(ext, "jpg") ||
       strEqualsIgnoreCase(ext, "jpeg") ||
       strEqualsIgnoreCase(ext, "png")){
        return INPUT_IMAGE;
    }
    if(strEqualsIgnoreCase(ext, "gif")){
        return INPUT_GIF;
    }
    if(strEqualsIgnoreCase(ext, "mp4")){
        return INPUT_MP4;
    }
    if(strEqualsIgnoreCase(ext, "asca")){
        return INPUT_ASCA;
    }

    return INPUT_UNKNOWN;
}

static bool setMode(CliConfig *config, CliMode newMode){
    if(config->mode != MODE_NONE && config->mode != newMode){
        fprintf(stderr, "Error: Modes (-i/-o, -d, --inspect) are mutually exclusive.\n");
        return false;
    }

    config->mode = newMode;
    return true;
}

static const char *requireArgValue(int argc, char *argv[], int *idx, const char *flag){
    if(*idx + 1 >= argc){
        fprintf(stderr, "Error: Missing value for '%s'.\n", flag);
        return NULL;
    }

    (*idx)++;
    return argv[*idx];
}

static AppStatus validateConfig(CliConfig *config, bool hasConvertOnlyOpts, bool hasLoopOpt){
    if(config->mode == MODE_HELP){
        return APP_OK;
    }
    if(config->mode == MODE_NONE){
        fprintf(stderr, "Error: No mode specified. Use -i/-o, -d, --inspect, or --help.\n");
        return APP_ERR_CLI;
    }

    if(config->mode == MODE_CONVERT){
        if(!config->inputPath || !config->outputPath){
            fprintf(stderr, "Error: Convert mode requires both -i <input> and -o <output>.\n");
            return APP_ERR_CLI;
        }
        if(hasLoopOpt){
            fprintf(stderr, "Error: --loop is only valid in -d/--display mode.\n");
            return APP_ERR_CLI;
        }
        if(config->scaleSet && (config->widthSet || config->heightSet)){
            fprintf(stderr, "Error: -s/--scale cannot be combined with -w/--width or -h/--height.\n");
            return APP_ERR_CLI;
        }

        config->inputFormat = detectInputFormatFromPath(config->inputPath);
        if(config->inputFormat == INPUT_UNKNOWN){
            fprintf(stderr, "Error: Unsupported input format for '%s' (expected .jpg, .jpeg, .png, .gif, .mp4, or .asca).\n",
                    config->inputPath);
            return APP_ERR_CLI;
        }

        if(config->outputFormat == FORMAT_AUTO){
            config->outputFormat = detectOutputFormatFromPath(config->outputPath);
        }
        if(config->outputFormat == FORMAT_AUTO){
            fprintf(stderr, "Error: Cannot determine output format from '%s'. Use .asca/.bmp/.gif or -f.\n",
                    config->outputPath);
            return APP_ERR_CLI;
        }
        if(config->inputFormat == INPUT_ASCA && config->outputFormat == FORMAT_ASCA){
            fprintf(stderr, "Error: Input is already .asca; output format must be bmp or gif.\n");
            return APP_ERR_CLI;
        }

        return APP_OK;
    }

    if(config->mode == MODE_DISPLAY){
        if(hasConvertOnlyOpts){
            fprintf(stderr, "Error: Convert-only options cannot be used with -d/--display.\n");
            return APP_ERR_CLI;
        }
        return APP_OK;
    }

    if(config->mode == MODE_INSPECT){
        if(hasConvertOnlyOpts || hasLoopOpt || config->fpsSet){
            fprintf(stderr, "Error: Extra options cannot be used with --inspect.\n");
            return APP_ERR_CLI;
        }
        return APP_OK;
    }

    return APP_ERR_CLI;
}

AppStatus cliParseArgs(int argc, char *argv[], CliConfig *config){
    if(!config){
        return APP_ERR_CLI;
    }

    cliInitDefaults(config);

    bool hasConvertOnlyOpts = false;
    bool hasLoopOpt = false;

    for(int i = 1; i < argc; i++){
        const char *arg = argv[i];

        if(strcmp(arg, "--help") == 0 || strcmp(arg, "-?") == 0){
            config->mode = MODE_HELP;
            return APP_OK;
        }
        else if(strcmp(arg, "-i") == 0 || strcmp(arg, "--input") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            if(!val || !setMode(config, MODE_CONVERT)){
                return APP_ERR_CLI;
            }
            config->inputPath = val;
        }
        else if(strcmp(arg, "-o") == 0 || strcmp(arg, "--output") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            if(!val || !setMode(config, MODE_CONVERT)){
                return APP_ERR_CLI;
            }
            config->outputPath = val;
        }
        else if(strcmp(arg, "-d") == 0 || strcmp(arg, "--display") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            if(!val || !setMode(config, MODE_DISPLAY)){
                return APP_ERR_CLI;
            }
            config->inputPath = val;
        }
        else if(strcmp(arg, "--inspect") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            if(!val || !setMode(config, MODE_INSPECT)){
                return APP_ERR_CLI;
            }
            config->inputPath = val;
        }
        else if(strcmp(arg, "-f") == 0 || strcmp(arg, "--format") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            if(!val || !parseOutputFormat(val, &config->outputFormat)){
                fprintf(stderr, "Error: Invalid format for '%s' (expected asca, bmp, or gif).\n", arg);
                return APP_ERR_CLI;
            }
            hasConvertOnlyOpts = true;
        }
        else if(strcmp(arg, "-w") == 0 || strcmp(arg, "--width") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            long long num = 0;
            if(!val || !parseLongLongRange(val, 1, MAX_GRID_DIM, &num)){
                fprintf(stderr, "Error: Invalid width for '%s' (expected 1..%d).\n", arg, MAX_GRID_DIM);
                return APP_ERR_CLI;
            }
            config->width = (uint16_t)num;
            config->widthSet = true;
            hasConvertOnlyOpts = true;
        }
        else if(strcmp(arg, "-h") == 0 || strcmp(arg, "--height") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            long long num = 0;
            if(!val || !parseLongLongRange(val, 1, MAX_GRID_DIM, &num)){
                fprintf(stderr, "Error: Invalid height for '%s' (expected 1..%d).\n", arg, MAX_GRID_DIM);
                return APP_ERR_CLI;
            }
            config->height = (uint16_t)num;
            config->heightSet = true;
            hasConvertOnlyOpts = true;
        }
        else if(strcmp(arg, "-s") == 0 || strcmp(arg, "--scale") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            float fval = 0.0f;
            if(!val || !parseFloatRange(val, 0.001f, 1.0f, &fval)){
                fprintf(stderr, "Error: Invalid scale for '%s' (expected 0.001..1.0).\n", arg);
                return APP_ERR_CLI;
            }
            config->scale = fval;
            config->scaleSet = true;
            hasConvertOnlyOpts = true;
        }
        else if(strcmp(arg, "-r") == 0 || strcmp(arg, "--fps") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            float fval = 0.0f;
            if(!val || !parseFloatRange(val, 0.1f, 120.0f, &fval)){
                fprintf(stderr, "Error: Invalid FPS for '%s' (expected 0.1..120.0).\n", arg);
                return APP_ERR_CLI;
            }
            config->fps = fval;
            config->fpsSet = true;
        }
        else if(strcmp(arg, "-b") == 0 || strcmp(arg, "--bpp") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            long long num = 0;
            if(!val || !parseLongLongRange(val, 8, 24, &num) || (num != 8 && num != 24)){
                fprintf(stderr, "Error: Invalid color depth for '%s' (expected 8 or 24).\n", arg);
                return APP_ERR_CLI;
            }
            config->bpp = (uint8_t)num;
            hasConvertOnlyOpts = true;
        }
        else if(strcmp(arg, "-e") == 0 || strcmp(arg, "--edge") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            float fval = 0.0f;
            if(!val || !parseFloatRange(val, 0.0f, 4.0f, &fval)){
                fprintf(stderr, "Error: Invalid edge threshold for '%s' (expected 0.0..4.0).\n", arg);
                return APP_ERR_CLI;
            }
            config->edgeThreshold = fval;
            hasConvertOnlyOpts = true;
        }
        else if(strcmp(arg, "-c") == 0 || strcmp(arg, "--char-ratio") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            float fval = 0.0f;
            if(!val || !parseFloatRange(val, 0.25f, 4.0f, &fval)){
                fprintf(stderr, "Error: Invalid char ratio for '%s' (expected 0.25..4.0).\n", arg);
                return APP_ERR_CLI;
            }
            config->charRatio = fval;
            hasConvertOnlyOpts = true;
        }
        else if(strcmp(arg, "--bg") == 0 || strcmp(arg, "--background") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            if(!val || !parseHexColor(val, config->bgRgb)){
                fprintf(stderr, "Error: Invalid color for '%s' (expected 6 hex digits RRGGBB).\n", arg);
                return APP_ERR_CLI;
            }
            hasConvertOnlyOpts = true;
        }
        else if(strcmp(arg, "--charset") == 0 || strcmp(arg, "--ramp") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            if(!val || !isValidCharset(val)){
                fprintf(stderr, "Error: Invalid charset for '%s' (min 2 printable ASCII chars).\n", arg);
                return APP_ERR_CLI;
            }
            config->charset = val;
            hasConvertOnlyOpts = true;
        }
        else if(strcmp(arg, "--frame") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            long long num = 0;
            if(!val || !parseLongLongRange(val, 0, (long long)UINT32_MAX, &num)){
                fprintf(stderr, "Error: Invalid frame index for '%s' (expected 0..4294967295).\n", arg);
                return APP_ERR_CLI;
            }
            config->frameIndex = (uint32_t)num;
            config->frameSet = true;
            hasConvertOnlyOpts = true;
        }
        else if(strcmp(arg, "--loop") == 0){
            const char *val = requireArgValue(argc, argv, &i, arg);
            long long num = 0;
            if(!val || !parseLongLongRange(val, 0, INT_MAX, &num)){
                fprintf(stderr, "Error: Invalid loop count for '%s' (expected >= 0).\n", arg);
                return APP_ERR_CLI;
            }
            config->loopCount = (int)num;
            hasLoopOpt = true;
        }
        else{
            fprintf(stderr, "Error: Unknown argument '%s'.\n", arg);
            return APP_ERR_CLI;
        }
    }

    return validateConfig(config, hasConvertOnlyOpts, hasLoopOpt);
}