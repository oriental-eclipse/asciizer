#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef ASCA_PI
    #define ASCA_PI 3.14159265358979323846f
#endif

#define PLATFORM_POPUP_MAX_COLS 320u
#define PLATFORM_POPUP_MAX_ROWS 120u

typedef enum{
    PLATFORM_PIPE_STDOUT = 0,
    PLATFORM_PIPE_STDERR = 1
} PlatformPipeStream;

typedef struct PlatformProc PlatformProc;

typedef struct{
    bool isTty;
    uint32_t origMode;
    uint32_t origCp;
} PlatformTermState;

bool platformGetExeDir(char *outBuf, size_t bufSize);
bool platformFindFfmpeg(char *outBuf, size_t bufSize);

PlatformProc *platformProcSpawn(const char *const argv[], PlatformPipeStream captureStream);
ptrdiff_t platformProcRead(PlatformProc *proc, uint8_t *buf, size_t maxBytes);
int platformProcClose(PlatformProc *proc, int *outExitCode);

bool platformTermInit(PlatformTermState *outState);
void platformTermRestore(const PlatformTermState *state);
bool platformTermSize(uint16_t *outCols, uint16_t *outRows);

bool platformIsPopupChild(void);
bool platformSpawnDisplayWindow(int argc, char *const argv[], uint16_t gridW, uint16_t gridH);
bool platformTermConfigurePopup(uint16_t gridW, uint16_t gridH, const char *title);
void platformTermSetTitle(const char *title);
void platformWaitKey(void);

uint64_t platformNowMs(void);
void platformSleepMs(uint64_t ms);
void platformTimerBegin(void);
void platformTimerEnd(void);

void platformInstallSigint(void);
bool platformStopRequested(void);
void platformResetStop(void);

#endif