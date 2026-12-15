/*
 * launcher.h — Game Session Injector API
 * Launches game, waits for target process, then loads ntoskrnl-ext.dll + ntosext.dll
 * C — Win32 API — Release x86
 */

#ifndef LAUNCHER_H
#define LAUNCHER_H

#ifdef __cplusplus
extern "C" {
#endif

/* Launcher configuration */
typedef struct {
    wchar_t exePath[MAX_PATH];         /* Full path to target executable */
    wchar_t rootPath[MAX_PATH];        /* Game root folder */
    wchar_t bypassPath[MAX_PATH];      /* Path to bypass component DLL */
    wchar_t botPath[MAX_PATH];         /* Path to bot extension DLL */
    int     waitForGame;               /* 1 = wait for target to start */
    int     autoInject;                /* 1 = auto-load when target found */
    int     verbose;                   /* 1 = show console output */
    int     injectDelay;               /* ms delay before loading (allows init) */
    int     monitor;                   /* 1 = keep running, reload on restart */
    int     maxRetries;                /* Max retries before giving up */
} LAUNCHER_CONFIG;

/* Start the injector — blocks until target exits or config says stop */
int nt_run_injector(LAUNCHER_CONFIG* config);

/* Standalone: find + load once (useful for testing) */
int nt_inject_once(const wchar_t* exePath,
                   const wchar_t* bypassPath,
                   const wchar_t* botPath,
                   int verbose);

#ifdef __cplusplus
}
#endif

#endif /* LAUNCHER_H */
