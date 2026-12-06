#ifdef _WIN32

#ifndef _WIN32_WINNT
    #define _WIN32_WINNT 0x0601
#endif
#define WIN32_LEAN_AND_MEAN

#include "platform.h"

#include <windows.h>
#include <mmsystem.h>

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
    #define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif

struct PlatformProc{
    HANDLE hProcess;
    HANDLE hRead;
};

static volatile sig_atomic_t gStopRequested = 0;

static BOOL WINAPI consoleCtrlHandler(DWORD ctrlType){
    switch(ctrlType){
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
            gStopRequested = 1;
            return TRUE;
        default:
            return FALSE;
    }
}

static wchar_t *utf8ToWide(const char *str){
    if(!str){
        return NULL;
    }

    int needed = MultiByteToWideChar(CP_UTF8, 0, str, -1, NULL, 0);
    if(needed <= 0){
        return NULL;
    }

    wchar_t *wide = (wchar_t *)malloc((size_t)needed * sizeof(wchar_t));
    if(!wide){
        return NULL;
    }

    if(MultiByteToWideChar(CP_UTF8, 0, str, -1, wide, needed) <= 0){
        free(wide);
        return NULL;
    }

    return wide;
}

static bool wideToUtf8(const wchar_t *wide, char *outBuf, size_t bufSize){
    if(!wide || !outBuf || bufSize == 0){
        return false;
    }

    int needed = WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);
    if(needed <= 0 || (size_t)needed > bufSize){
        return false;
    }

    return WideCharToMultiByte(CP_UTF8, 0, wide, -1, outBuf, (int)bufSize, NULL, NULL) > 0;
}

static bool appendStrBuf(char **buf, size_t *len, size_t *cap, const char *src, size_t srcLen){
    if(*len + srcLen + 1u > *cap){
        size_t nextCap = (*cap == 0) ? 256u : (*cap * 2u);
        while(nextCap < *len + srcLen + 1u){
            if(nextCap > SIZE_MAX / 2u){
                return false;
            }
            nextCap *= 2u;
        }
        char *grown = (char *)realloc(*buf, nextCap);
        if(!grown){
            return false;
        }
        *buf = grown;
        *cap = nextCap;
    }

    if(srcLen > 0){
        memcpy(*buf + *len, src, srcLen);
        *len += srcLen;
    }
    (*buf)[*len] = '\0';
    return true;
}

static bool appendCharBuf(char **buf, size_t *len, size_t *cap, char ch){
    return appendStrBuf(buf, len, cap, &ch, 1u);
}

static bool appendWinQuotedArg(char **buf, size_t *len, size_t *cap, const char *arg){
    bool needsQuotes = (arg[0] == '\0');
    for(const char *p = arg; *p != '\0'; p++){
        if(*p == ' ' || *p == '\t' || *p == '\n' || *p == '\v' || *p == '"'){
            needsQuotes = true;
            break;
        }
    }

    if(!needsQuotes){
        return appendStrBuf(buf, len, cap, arg, strlen(arg));
    }

    if(!appendCharBuf(buf, len, cap, '"')){
        return false;
    }

    const char *p = arg;
    while(*p != '\0'){
        size_t backslashes = 0;
        while(*p == '\\'){
            backslashes++;
            p++;
        }

        if(*p == '\0'){
            for(size_t i = 0; i < backslashes * 2u; i++){
                if(!appendCharBuf(buf, len, cap, '\\')){
                    return false;
                }
            }
            break;
        }
        else if(*p == '"'){
            for(size_t i = 0; i < backslashes * 2u + 1u; i++){
                if(!appendCharBuf(buf, len, cap, '\\')){
                    return false;
                }
            }
            if(!appendCharBuf(buf, len, cap, '"')){
                return false;
            }
            p++;
        }
        else{
            for(size_t i = 0; i < backslashes; i++){
                if(!appendCharBuf(buf, len, cap, '\\')){
                    return false;
                }
            }
            if(!appendCharBuf(buf, len, cap, *p)){
                return false;
            }
            p++;
        }
    }

    return appendCharBuf(buf, len, cap, '"');
}

static wchar_t *buildWindowsCmdLine(const char *const argv[]){
    char *cmdUtf8 = NULL;
    size_t len = 0;
    size_t cap = 0;

    for(size_t i = 0; argv[i] != NULL; i++){
        if(i > 0){
            if(!appendCharBuf(&cmdUtf8, &len, &cap, ' ')){
                free(cmdUtf8);
                return NULL;
            }
        }
        if(!appendWinQuotedArg(&cmdUtf8, &len, &cap, argv[i])){
            free(cmdUtf8);
            return NULL;
        }
    }

    if(!cmdUtf8){
        return NULL;
    }

    wchar_t *wideCmd = utf8ToWide(cmdUtf8);
    free(cmdUtf8);
    return wideCmd;
}

static bool getExePathUtf8(char *outBuf, size_t bufSize){
    if(!outBuf || bufSize < 2u){
        return false;
    }

    wchar_t widePath[4096];
    DWORD len = GetModuleFileNameW(NULL, widePath, (DWORD)(sizeof(widePath) / sizeof(widePath[0])));
    if(len == 0 || len >= (DWORD)(sizeof(widePath) / sizeof(widePath[0]))){
        outBuf[0] = '\0';
        return false;
    }

    return wideToUtf8(widePath, outBuf, bufSize);
}

bool platformGetExeDir(char *outBuf, size_t bufSize){
    if(!getExePathUtf8(outBuf, bufSize)){
        return false;
    }

    char *lastBack = strrchr(outBuf, '\\');
    char *lastFwd = strrchr(outBuf, '/');
    char *lastSep = lastBack;
    if(lastFwd && (!lastSep || lastFwd > lastSep)){
        lastSep = lastFwd;
    }

    if(!lastSep){
        outBuf[0] = '\0';
        return false;
    }

    *lastSep = '\0';
    return true;
}

bool platformFindFfmpeg(char *outBuf, size_t bufSize){
    if(!outBuf || bufSize < 12u){
        return false;
    }

    char exeDir[4096];
    if(platformGetExeDir(exeDir, sizeof(exeDir))){
        char candidate[4128];
        int written = snprintf(candidate, sizeof(candidate), "%s\\ffmpeg.exe", exeDir);
        if(written > 0 && (size_t)written < sizeof(candidate)){
            wchar_t *wideCand = utf8ToWide(candidate);
            if(wideCand){
                DWORD attr = GetFileAttributesW(wideCand);
                free(wideCand);
                if(attr != INVALID_FILE_ATTRIBUTES &&
                   (attr & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
                   (size_t)written + 1u <= bufSize){
                    memcpy(outBuf, candidate, (size_t)written + 1u);
                    return true;
                }
            }
        }
    }

    const char *fallback = "ffmpeg.exe";
    size_t fallbackLen = strlen(fallback);
    if(fallbackLen + 1u > bufSize){
        return false;
    }

    memcpy(outBuf, fallback, fallbackLen + 1u);
    return true;
}

PlatformProc *platformProcSpawn(const char *const argv[], PlatformPipeStream captureStream){
    if(!argv || !argv[0]){
        return NULL;
    }

    wchar_t *wideCmd = buildWindowsCmdLine(argv);
    if(!wideCmd){
        return NULL;
    }

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hRead = NULL;
    HANDLE hWrite = NULL;
    HANDLE hNull = INVALID_HANDLE_VALUE;
    PlatformProc *proc = NULL;

    if(!CreatePipe(&hRead, &hWrite, &sa, 0)){
        goto fail;
    }
    if(!SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0)){
        goto fail;
    }

    hNull = CreateFileW(L"NUL",
                        GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE,
                        &sa,
                        OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL,
                        NULL);
    if(hNull == INVALID_HANDLE_VALUE){
        goto fail;
    }

    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = hNull;

    if(captureStream == PLATFORM_PIPE_STDOUT){
        si.hStdOutput = hWrite;
        si.hStdError = hNull;
    }
    else{
        si.hStdOutput = hNull;
        si.hStdError = hWrite;
    }

    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));

    BOOL ok = CreateProcessW(NULL, wideCmd, NULL, NULL, TRUE,
                             CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    if(!ok){
        goto fail;
    }

    CloseHandle(pi.hThread);
    CloseHandle(hWrite);
    CloseHandle(hNull);
    free(wideCmd);

    proc = (PlatformProc *)calloc(1u, sizeof(PlatformProc));
    if(!proc){
        CloseHandle(hRead);
        TerminateProcess(pi.hProcess, 1u);
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hProcess);
        return NULL;
    }

    proc->hProcess = pi.hProcess;
    proc->hRead = hRead;
    return proc;

fail:
    if(hNull != INVALID_HANDLE_VALUE){
        CloseHandle(hNull);
    }
    if(hWrite){
        CloseHandle(hWrite);
    }
    if(hRead){
        CloseHandle(hRead);
    }
    free(wideCmd);
    return NULL;
}

ptrdiff_t platformProcRead(PlatformProc *proc, uint8_t *buf, size_t maxBytes){
    if(!proc || !proc->hRead || !buf || maxBytes == 0){
        return -1;
    }

    DWORD toRead = (maxBytes > 0x7FFFFFFFu) ? 0x7FFFFFFFu : (DWORD)maxBytes;
    DWORD bytesRead = 0;

    if(!ReadFile(proc->hRead, buf, toRead, &bytesRead, NULL)){
        if(GetLastError() == ERROR_BROKEN_PIPE){
            return 0;
        }
        return -1;
    }

    return (ptrdiff_t)bytesRead;
}

int platformProcClose(PlatformProc *proc, int *outExitCode){
    if(!proc){
        return -1;
    }

    if(proc->hRead){
        CloseHandle(proc->hRead);
        proc->hRead = NULL;
    }

    int res = -1;
    int exitCode = -1;

    if(proc->hProcess){
        if(WaitForSingleObject(proc->hProcess, INFINITE) == WAIT_OBJECT_0){
            DWORD rawCode = 0;
            if(GetExitCodeProcess(proc->hProcess, &rawCode)){
                exitCode = (int)rawCode;
                res = 0;
            }
        }
        CloseHandle(proc->hProcess);
        proc->hProcess = NULL;
    }

    if(outExitCode){
        *outExitCode = exitCode;
    }

    free(proc);
    return res;
}

bool platformTermInit(PlatformTermState *outState){
    if(!outState){
        return false;
    }

    memset(outState, 0, sizeof(*outState));

    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if(hOut == INVALID_HANDLE_VALUE || !hOut || !GetConsoleMode(hOut, &mode)){
        outState->isTty = false;
        return true;
    }

    outState->isTty = true;
    outState->origMode = (uint32_t)mode;
    outState->origCp = (uint32_t)GetConsoleOutputCP();

    (void)SetConsoleMode(hOut, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    (void)SetConsoleOutputCP(CP_UTF8);
    return true;
}

void platformTermRestore(const PlatformTermState *state){
    if(!state || !state->isTty){
        return;
    }

    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if(hOut != INVALID_HANDLE_VALUE && hOut){
        (void)SetConsoleMode(hOut, (DWORD)state->origMode);
    }
    if(state->origCp != 0){
        (void)SetConsoleOutputCP((UINT)state->origCp);
    }
}

bool platformTermSize(uint16_t *outCols, uint16_t *outRows){
    if(!outCols || !outRows){
        return false;
    }

    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if(hOut == INVALID_HANDLE_VALUE || !hOut){
        return false;
    }

    CONSOLE_SCREEN_BUFFER_INFO csbi;
    if(!GetConsoleScreenBufferInfo(hOut, &csbi)){
        return false;
    }

    int cols = (int)csbi.srWindow.Right - (int)csbi.srWindow.Left + 1;
    int rows = (int)csbi.srWindow.Bottom - (int)csbi.srWindow.Top + 1;
    if(cols <= 0 || rows <= 0){
        return false;
    }

    *outCols = (uint16_t)cols;
    *outRows = (uint16_t)rows;
    return true;
}

bool platformIsPopupChild(void){
    const char *val = getenv("ASCIIZER_WINDOW_CHILD");
    return (val != NULL && val[0] == '1');
}

bool platformSpawnDisplayWindow(int argc, char *const argv[], uint16_t gridW, uint16_t gridH){
    (void)gridW;
    (void)gridH;

    if(argc <= 0 || !argv){
        return false;
    }

    char exePath[4096];
    if(!getExePathUtf8(exePath, sizeof(exePath))){
        return false;
    }

    size_t count = (size_t)argc;
    const char **childArgv = (const char **)calloc(count + 2u, sizeof(char *));
    if(!childArgv){
        return false;
    }

    childArgv[0] = "conhost.exe";
    childArgv[1] = exePath;
    for(size_t i = 1u; i < count; i++){
        childArgv[i + 1u] = argv[i];
    }
    childArgv[count + 1u] = NULL;

    wchar_t *wideCmd = buildWindowsCmdLine(childArgv);
    free(childArgv);
    if(!wideCmd){
        return false;
    }

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);

    (void)SetEnvironmentVariableW(L"ASCIIZER_WINDOW_CHILD", L"1");

    BOOL ok = CreateProcessW(NULL, wideCmd, NULL, NULL, FALSE,
                             CREATE_NEW_PROCESS_GROUP, NULL, NULL, &si, &pi);

    if(!ok){
        free(wideCmd);
        const char **fallbackArgv = (const char **)calloc(count + 1u, sizeof(char *));
        if(fallbackArgv){
            fallbackArgv[0] = exePath;
            for(size_t i = 1u; i < count; i++){
                fallbackArgv[i] = argv[i];
            }
            fallbackArgv[count] = NULL;

            wideCmd = buildWindowsCmdLine(fallbackArgv);
            free(fallbackArgv);
            if(wideCmd){
                ok = CreateProcessW(NULL, wideCmd, NULL, NULL, FALSE,
                                    CREATE_NEW_CONSOLE, NULL, NULL, &si, &pi);
            }
        }
    }

    (void)SetEnvironmentVariableW(L"ASCIIZER_WINDOW_CHILD", NULL);
    free(wideCmd);

    if(!ok){
        return false;
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void platformTermSetTitle(const char *title){
    if(!title){
        return;
    }

    wchar_t *wide = utf8ToWide(title);
    if(!wide){
        return;
    }

    (void)SetConsoleTitleW(wide);
    free(wide);
}

bool platformTermConfigurePopup(uint16_t gridW, uint16_t gridH, const char *title){
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if(hOut == INVALID_HANDLE_VALUE || !hOut){
        return false;
    }

    uint16_t targetCols = gridW;
    uint16_t targetRows = gridH;
    if(targetCols < 20u){
        targetCols = 20u;
    }
    if(targetRows < 5u){
        targetRows = 5u;
    }
    if(targetCols > PLATFORM_POPUP_MAX_COLS){
        targetCols = PLATFORM_POPUP_MAX_COLS;
    }
    if(targetRows > PLATFORM_POPUP_MAX_ROWS){
        targetRows = PLATFORM_POPUP_MAX_ROWS;
    }

    static const SHORT FONT_HEIGHTS[] = {16, 14, 12, 10, 8, 6};
    size_t numFonts = sizeof(FONT_HEIGHTS) / sizeof(FONT_HEIGHTS[0]);
    COORD largest = GetLargestConsoleWindowSize(hOut);

    for(size_t i = 0; i < numFonts; i++){
        CONSOLE_FONT_INFOEX cfi;
        memset(&cfi, 0, sizeof(cfi));
        cfi.cbSize = sizeof(cfi);
        cfi.dwFontSize.X = 0;
        cfi.dwFontSize.Y = FONT_HEIGHTS[i];
        cfi.FontFamily = FF_MODERN | FIXED_PITCH;
        cfi.FontWeight = FW_NORMAL;
        wcscpy(cfi.FaceName, L"Consolas");

        if(SetCurrentConsoleFontEx(hOut, FALSE, &cfi)){
            largest = GetLargestConsoleWindowSize(hOut);
            SHORT availCols = (largest.X > 4) ? (SHORT)(largest.X - 4) : largest.X;
            SHORT availRows = (largest.Y > 4) ? (SHORT)(largest.Y - 4) : largest.Y;
            if((SHORT)targetCols <= availCols && (SHORT)targetRows <= availRows){
                break;
            }
        }
    }

    if(largest.X > 0 && targetCols > (uint16_t)largest.X){
        targetCols = (uint16_t)largest.X;
    }
    if(largest.Y > 0 && targetRows > (uint16_t)largest.Y){
        targetRows = (uint16_t)largest.Y;
    }

    SMALL_RECT tinyRect = {0, 0, 1, 1};
    (void)SetConsoleWindowInfo(hOut, TRUE, &tinyRect);

    COORD bufSize;
    bufSize.X = (SHORT)targetCols;
    bufSize.Y = (SHORT)targetRows;
    (void)SetConsoleScreenBufferSize(hOut, bufSize);

    SMALL_RECT winRect;
    winRect.Left = 0;
    winRect.Top = 0;
    winRect.Right = (SHORT)(targetCols - 1u);
    winRect.Bottom = (SHORT)(targetRows - 1u);
    (void)SetConsoleWindowInfo(hOut, TRUE, &winRect);

    if(title){
        platformTermSetTitle(title);
    }

    return true;
}

void platformWaitKey(void){
    HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    if(hIn == INVALID_HANDLE_VALUE || !hIn){
        return;
    }

    (void)FlushConsoleInputBuffer(hIn);

    while(gStopRequested == 0){
        DWORD waitRes = WaitForSingleObject(hIn, 50u);
        if(waitRes != WAIT_OBJECT_0){
            continue;
        }

        INPUT_RECORD rec;
        DWORD eventsRead = 0;
        if(!ReadConsoleInputW(hIn, &rec, 1u, &eventsRead) || eventsRead == 0){
            break;
        }

        if(rec.EventType == KEY_EVENT && rec.Event.KeyEvent.bKeyDown){
            WORD vk = rec.Event.KeyEvent.wVirtualKeyCode;
            if(vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU &&
               vk != VK_CAPITAL && vk != VK_NUMLOCK && vk != VK_SCROLL){
                break;
            }
        }
    }
}

uint64_t platformNowMs(void){
    LARGE_INTEGER freq;
    LARGE_INTEGER counter;
    if(!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0 ||
       !QueryPerformanceCounter(&counter)){
        return 0;
    }

    int64_t secs = counter.QuadPart / freq.QuadPart;
    int64_t rem = counter.QuadPart % freq.QuadPart;
    return (uint64_t)secs * 1000u + (uint64_t)((rem * 1000LL) / freq.QuadPart);
}

void platformSleepMs(uint64_t ms){
    if(ms == 0){
        return;
    }

    uint64_t target = platformNowMs() + ms;
    while(gStopRequested == 0){
        uint64_t now = platformNowMs();
        if(now >= target){
            break;
        }
        uint64_t remaining = target - now;
        DWORD slice = (remaining > 20u) ? 20u : (DWORD)remaining;
        Sleep(slice);
    }
}

void platformTimerBegin(void){
    (void)timeBeginPeriod(1u);
}

void platformTimerEnd(void){
    (void)timeEndPeriod(1u);
}

void platformInstallSigint(void){
    (void)SetConsoleCtrlHandler(consoleCtrlHandler, TRUE);
}

bool platformStopRequested(void){
    return gStopRequested != 0;
}

void platformResetStop(void){
    gStopRequested = 0;
}

#endif