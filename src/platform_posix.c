#define _POSIX_C_SOURCE 200809L

#include "platform.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

struct PlatformProc{
    pid_t pid;
    int readFd;
};

static volatile sig_atomic_t gStopRequested = 0;

static void handleSignal(int sig){
    (void)sig;
    gStopRequested = 1;
}

static bool getExePath(char *outBuf, size_t bufSize){
    if(!outBuf || bufSize < 2u){
        return false;
    }

    ssize_t len = readlink("/proc/self/exe", outBuf, bufSize - 1u);
    if(len <= 0 || (size_t)len >= bufSize){
        outBuf[0] = '\0';
        return false;
    }

    outBuf[len] = '\0';
    return true;
}

static bool existsInPath(const char *cmd){
    if(!cmd || cmd[0] == '\0'){
        return false;
    }

    const char *pathEnv = getenv("PATH");
    if(!pathEnv){
        return false;
    }

    const char *start = pathEnv;
    while(*start != '\0'){
        const char *colon = strchr(start, ':');
        size_t dirLen = colon ? (size_t)(colon - start) : strlen(start);

        if(dirLen > 0 && dirLen < 3800u){
            char candidate[4096];
            int written = snprintf(candidate, sizeof(candidate), "%.*s/%s",
                                   (int)dirLen, start, cmd);
            if(written > 0 && (size_t)written < sizeof(candidate) &&
               access(candidate, X_OK) == 0){
                return true;
            }
        }

        if(!colon){
            break;
        }
        start = colon + 1;
    }

    return false;
}

bool platformGetExeDir(char *outBuf, size_t bufSize){
    if(!getExePath(outBuf, bufSize)){
        return false;
    }

    char *lastSlash = strrchr(outBuf, '/');
    if(!lastSlash){
        outBuf[0] = '\0';
        return false;
    }

    if(lastSlash == outBuf){
        outBuf[1] = '\0';
    }
    else{
        *lastSlash = '\0';
    }

    return true;
}

bool platformFindFfmpeg(char *outBuf, size_t bufSize){
    if(!outBuf || bufSize < 8u){
        return false;
    }

    char exeDir[4096];
    if(platformGetExeDir(exeDir, sizeof(exeDir))){
        char candidate[4128];
        int written = snprintf(candidate, sizeof(candidate), "%s/ffmpeg", exeDir);
        if(written > 0 && (size_t)written < sizeof(candidate) &&
           access(candidate, X_OK) == 0){
            if((size_t)written + 1u <= bufSize){
                memcpy(outBuf, candidate, (size_t)written + 1u);
                return true;
            }
        }
    }

    const char *fallback = "ffmpeg";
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

    size_t argc = 0;
    while(argv[argc] != NULL){
        argc++;
    }

    char **execArgv = (char **)calloc(argc + 1u, sizeof(char *));
    if(!execArgv){
        return NULL;
    }

    for(size_t i = 0; i < argc; i++){
        execArgv[i] = (char *)(uintptr_t)argv[i];
    }

    int pipeFd[2] = {-1, -1};
    if(pipe(pipeFd) != 0){
        free(execArgv);
        return NULL;
    }

    PlatformProc *proc = (PlatformProc *)calloc(1u, sizeof(PlatformProc));
    if(!proc){
        close(pipeFd[0]);
        close(pipeFd[1]);
        free(execArgv);
        return NULL;
    }

    pid_t pid = fork();
    if(pid < 0){
        close(pipeFd[0]);
        close(pipeFd[1]);
        free(proc);
        free(execArgv);
        return NULL;
    }

    if(pid == 0){
        close(pipeFd[0]);

        int devNull = open("/dev/null", O_RDWR);
        if(devNull >= 0){
            (void)dup2(devNull, STDIN_FILENO);
        }

        if(captureStream == PLATFORM_PIPE_STDOUT){
            (void)dup2(pipeFd[1], STDOUT_FILENO);
            if(devNull >= 0){
                (void)dup2(devNull, STDERR_FILENO);
            }
        }
        else{
            (void)dup2(pipeFd[1], STDERR_FILENO);
            if(devNull >= 0){
                (void)dup2(devNull, STDOUT_FILENO);
            }
        }

        if(devNull >= 0 && devNull > STDERR_FILENO){
            close(devNull);
        }
        close(pipeFd[1]);

        execvp(execArgv[0], execArgv);
        _exit(127);
    }

    close(pipeFd[1]);
    free(execArgv);

    proc->pid = pid;
    proc->readFd = pipeFd[0];
    return proc;
}

ptrdiff_t platformProcRead(PlatformProc *proc, uint8_t *buf, size_t maxBytes){
    if(!proc || proc->readFd < 0 || !buf || maxBytes == 0){
        return -1;
    }

    ssize_t n = 0;
    do{
        n = read(proc->readFd, buf, maxBytes);
    } while(n < 0 && errno == EINTR);

    return (ptrdiff_t)n;
}

int platformProcClose(PlatformProc *proc, int *outExitCode){
    if(!proc){
        return -1;
    }

    if(proc->readFd >= 0){
        close(proc->readFd);
        proc->readFd = -1;
    }

    int wstatus = 0;
    pid_t res = -1;
    do{
        res = waitpid(proc->pid, &wstatus, 0);
    } while(res < 0 && errno == EINTR);

    int exitCode = -1;
    if(res >= 0){
        if(WIFEXITED(wstatus)){
            exitCode = WEXITSTATUS(wstatus);
        }
        else if(WIFSIGNALED(wstatus)){
            exitCode = 128 + WTERMSIG(wstatus);
        }
    }

    if(outExitCode){
        *outExitCode = exitCode;
    }

    free(proc);
    return (res >= 0) ? 0 : -1;
}

bool platformTermInit(PlatformTermState *outState){
    if(!outState){
        return false;
    }

    memset(outState, 0, sizeof(*outState));
    outState->isTty = (isatty(STDOUT_FILENO) != 0);
    return true;
}

void platformTermRestore(const PlatformTermState *state){
    (void)state;
}

bool platformTermSize(uint16_t *outCols, uint16_t *outRows){
    if(!outCols || !outRows){
        return false;
    }
    if(!isatty(STDOUT_FILENO)){
        return false;
    }

    struct winsize ws;
    memset(&ws, 0, sizeof(ws));
    if(ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) != 0 || ws.ws_col == 0 || ws.ws_row == 0){
        return false;
    }

    *outCols = (uint16_t)ws.ws_col;
    *outRows = (uint16_t)ws.ws_row;
    return true;
}

bool platformIsPopupChild(void){
    const char *val = getenv("ASCIIZER_WINDOW_CHILD");
    return (val != NULL && val[0] == '1');
}

bool platformSpawnDisplayWindow(int argc, char *const argv[], uint16_t gridW, uint16_t gridH){
    if(argc <= 0 || !argv){
        return false;
    }

    const char *disp = getenv("DISPLAY");
    const char *wayland = getenv("WAYLAND_DISPLAY");
    if((!disp || disp[0] == '\0') && (!wayland || wayland[0] == '\0')){
        return false;
    }

    char exePath[4096];
    if(!getExePath(exePath, sizeof(exePath))){
        return false;
    }

    uint16_t cols = gridW;
    uint16_t rows = gridH;
    if(cols < 20u){
        cols = 20u;
    }
    if(rows < 5u){
        rows = 5u;
    }
    if(cols > 240u){
        cols = 240u;
    }
    if(rows > 80u){
        rows = 80u;
    }

    char optA[64];
    char optB[64];
    const char *prefix[16];
    size_t prefixLen = 0;

    if(existsInPath("kitty")){
        snprintf(optA, sizeof(optA), "initial_window_width=%uc", cols);
        snprintf(optB, sizeof(optB), "initial_window_height=%uc", rows);
        prefix[prefixLen++] = "kitty";
        prefix[prefixLen++] = "-o";
        prefix[prefixLen++] = "remember_window_size=no";
        prefix[prefixLen++] = "-o";
        prefix[prefixLen++] = optA;
        prefix[prefixLen++] = "-o";
        prefix[prefixLen++] = optB;
        prefix[prefixLen++] = "--title";
        prefix[prefixLen++] = "asciizer";
    }
    else if(existsInPath("alacritty")){
        snprintf(optA, sizeof(optA), "window.dimensions.columns=%u", cols);
        snprintf(optB, sizeof(optB), "window.dimensions.lines=%u", rows);
        prefix[prefixLen++] = "alacritty";
        prefix[prefixLen++] = "--title";
        prefix[prefixLen++] = "asciizer";
        prefix[prefixLen++] = "-o";
        prefix[prefixLen++] = optA;
        prefix[prefixLen++] = "-o";
        prefix[prefixLen++] = optB;
        prefix[prefixLen++] = "-e";
    }
    else if(existsInPath("gnome-terminal")){
        snprintf(optA, sizeof(optA), "--geometry=%ux%u", cols, rows);
        prefix[prefixLen++] = "gnome-terminal";
        prefix[prefixLen++] = "--title=asciizer";
        prefix[prefixLen++] = optA;
        prefix[prefixLen++] = "--";
    }
    else if(existsInPath("xfce4-terminal")){
        snprintf(optA, sizeof(optA), "--geometry=%ux%u", cols, rows);
        prefix[prefixLen++] = "xfce4-terminal";
        prefix[prefixLen++] = "--title=asciizer";
        prefix[prefixLen++] = optA;
        prefix[prefixLen++] = "-x";
    }
    else if(existsInPath("xterm")){
        snprintf(optA, sizeof(optA), "%ux%u", cols, rows);
        prefix[prefixLen++] = "xterm";
        prefix[prefixLen++] = "-bg";
        prefix[prefixLen++] = "black";
        prefix[prefixLen++] = "-fg";
        prefix[prefixLen++] = "white";
        prefix[prefixLen++] = "-fa";
        prefix[prefixLen++] = "Monospace";
        prefix[prefixLen++] = "-fs";
        prefix[prefixLen++] = "10";
        prefix[prefixLen++] = "-T";
        prefix[prefixLen++] = "asciizer";
        prefix[prefixLen++] = "-geometry";
        prefix[prefixLen++] = optA;
        prefix[prefixLen++] = "-e";
    }
    else{
        return false;
    }

    size_t count = (size_t)argc;
    char **execArgv = (char **)calloc(prefixLen + count + 1u, sizeof(char *));
    if(!execArgv){
        return false;
    }

    size_t idx = 0;
    for(size_t i = 0; i < prefixLen; i++){
        execArgv[idx++] = (char *)(uintptr_t)prefix[i];
    }
    execArgv[idx++] = exePath;
    for(size_t i = 1u; i < count; i++){
        execArgv[idx++] = argv[i];
    }
    execArgv[idx] = NULL;

    pid_t pid = fork();
    if(pid < 0){
        free(execArgv);
        return false;
    }

    if(pid == 0){
        pid_t grand = fork();
        if(grand < 0){
            _exit(127);
        }
        if(grand > 0){
            _exit(0);
        }

        (void)setsid();
        (void)setenv("ASCIIZER_WINDOW_CHILD", "1", 1);

        int devNull = open("/dev/null", O_RDWR);
        if(devNull >= 0){
            (void)dup2(devNull, STDIN_FILENO);
            (void)dup2(devNull, STDOUT_FILENO);
            (void)dup2(devNull, STDERR_FILENO);
            if(devNull > STDERR_FILENO){
                close(devNull);
            }
        }

        execvp(execArgv[0], execArgv);
        _exit(127);
    }

    int wstatus = 0;
    while(waitpid(pid, &wstatus, 0) < 0 && errno == EINTR){
    }

    free(execArgv);
    return true;
}

void platformTermSetTitle(const char *title){
    if(!title || !isatty(STDOUT_FILENO)){
        return;
    }

    fprintf(stdout, "\x1b]0;%s\x07", title);
    fflush(stdout);
}

bool platformTermConfigurePopup(uint16_t gridW, uint16_t gridH, const char *title){
    if(!isatty(STDOUT_FILENO)){
        return false;
    }

    uint16_t cols = (gridW > 240u) ? 240u : ((gridW < 20u) ? 20u : gridW);
    uint16_t rows = (gridH > 80u) ? 80u : ((gridH < 5u) ? 5u : gridH);

    fprintf(stdout, "\x1b[8;%u;%ut", rows, cols);
    if(title){
        fprintf(stdout, "\x1b]0;%s\x07", title);
    }
    fflush(stdout);
    return true;
}

void platformWaitKey(void){
    if(!isatty(STDIN_FILENO)){
        return;
    }

    struct termios orig;
    if(tcgetattr(STDIN_FILENO, &orig) != 0){
        return;
    }

    struct termios raw = orig;
    raw.c_lflag &= (tcflag_t)~(ICANON | ECHO);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 1;

    (void)tcsetattr(STDIN_FILENO, TCSANOW, &raw);

    unsigned char ch = 0;
    while(gStopRequested == 0){
        ssize_t n = read(STDIN_FILENO, &ch, 1u);
        if(n > 0){
            break;
        }
        if(n < 0 && errno != EINTR){
            break;
        }
    }

    (void)tcsetattr(STDIN_FILENO, TCSANOW, &orig);
}

uint64_t platformNowMs(void){
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC, &ts) != 0){
        return 0;
    }

    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000L);
}

void platformSleepMs(uint64_t ms){
    if(ms == 0){
        return;
    }

    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000u);
    req.tv_nsec = (long)((ms % 1000u) * 1000000u);

    struct timespec rem = {0, 0};
    while(nanosleep(&req, &rem) != 0){
        if(errno != EINTR || gStopRequested != 0){
            break;
        }
        req = rem;
    }
}

void platformTimerBegin(void){
}

void platformTimerEnd(void){
}

void platformInstallSigint(void){
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handleSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    (void)sigaction(SIGINT, &sa, NULL);
    (void)sigaction(SIGTERM, &sa, NULL);
}

bool platformStopRequested(void){
    return gStopRequested != 0;
}

void platformResetStop(void){
    gStopRequested = 0;
}