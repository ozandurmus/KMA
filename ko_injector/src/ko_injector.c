/*
 * launcher.c — Game Session Injector / DLL Loader
 *
 * Features:
 *   - Locates target game process
 *   - Finds game modules (x3.xem, xcorona.xem)
 *   - Injects ntoskrnl-ext.dll (bypass component)
 *   - Injects ntosext.dll (bot engine)
 *   - Optional auto-restart monitoring
 *
 * C — Win32 API — Release x86
 * Compiled: Visual Studio 2019+ / 2022, Release x86 (x86 native)
 */

#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <stdarg.h>
#include "ntos_common.h"
#include "launcher.h"

#pragma comment(lib, "psapi.lib")

/* ========================================================================== */
/*  LOCAL HELPER FUNCTIONS                                                     */
/* ========================================================================== */

/* Console output helper */
static void nt_print(const wchar_t* fmt, ...)
{
    va_list args;
    va_start(args, fmt);

    DWORD written;
    HANDLE hStdOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hStdOut != INVALID_HANDLE_VALUE) {
        wchar_t buf[512];
        int len = _vsnwprintf_s(buf, _countof(buf), fmt, args);
        if (len > 0) {
            WriteConsoleW(hStdOut, buf, len, &written, NULL);
            WriteConsoleW(hStdOut, L"\n", 1, &written, NULL);
        }
    } else {
        wchar_t buf[512];
        int len = _vsnwprintf_s(buf, _countof(buf), fmt, args);
        if (len > 0) {
            OutputDebugStringW(buf);
        }
    }
    va_end(args);
}

/* Get current module path (for resolving relative DLL paths) */
static int nt_get_self_path(wchar_t* path, size_t maxLen)
{
    DWORD len = GetModuleFileNameW(NULL, path, (DWORD)maxLen);
    if (len == 0 || len == maxLen)
        return 0;

    wchar_t* lastSlash = wcsrchr(path, L'\\');
    if (lastSlash) {
        *(lastSlash + 1) = L'\0';
        return 1;
    }
    return 0;
}

/* Combine path + filename safely */
static int nt_path_combine(wchar_t* out, size_t outLen,
                           const wchar_t* dir, const wchar_t* file)
{
    int ret = _snwprintf_s(out, outLen, _TRUNCATE, L"%s%s", dir, file);
    return ret > 0 ? 1 : 0;
}

/* Wait for a process to appear */
static unsigned int nt_wait_for_process(const wchar_t* procName, int timeoutSec)
{
    int elapsed = 0;
    while (elapsed < timeoutSec) {
        unsigned int pid = nt_find_process(procName);
        if (pid > 0)
            return pid;

        Sleep(1000);
        elapsed++;
    }
    return 0;
}

/* Find the game module base address */
static unsigned int nt_find_game_base(unsigned int pid)
{
    return nt_find_module(pid, NTOS_X3_XEM);
}

/* Find xcorona.xem module */
static unsigned int nt_find_xcorona_base(unsigned int pid)
{
    return nt_find_module(pid, NTOS_XCORONA_XEM);
}

/* ========================================================================== */
/*  CORE INJECTOR FUNCTIONS                                                    */
/* ========================================================================== */

int nt_inject_once(const wchar_t* exePath,
                   const wchar_t* bypassPath,
                   const wchar_t* botPath,
                   int verbose)
{
    (void)exePath;
    if (verbose)
        nt_print(L"[*] Process Instrumentation Framework v3.0");

    /* Step 1: Find target game process */
    if (verbose)
        nt_print(L"[*] Locating target process...");

    unsigned int pid = nt_find_process(NTOS_PROC_NAME);
    if (pid == 0) {
        if (verbose)
            nt_print(L"[!] Target process not found. Is the game running?");
        return 0;
    }

    if (verbose)
        nt_print(L"[+] Target located — PID: %u", pid);

    /* Step 2: Find game modules */
    if (verbose)
        nt_print(L"[*] Scanning game modules...");

    unsigned int gameBase   = nt_find_game_base(pid);
    unsigned int gameModule2Base  = nt_find_xcorona_base(pid);

    if (gameBase)
        if (verbose)
            nt_print(L"[+] Game module found at 0x%08X", gameBase);
    if (gameModule2Base)
        if (verbose)
            nt_print(L"[+] Secondary module found at 0x%08X", gameModule2Base);

    if (!gameBase && !gameModule2Base) {
        if (verbose)
            nt_print(L"[!] Game modules not fully loaded.");
        /* Don't fail — still try to inject */
    }

    /* Step 3: Inject bypass component */
    if (bypassPath && bypassPath[0]) {
        if (verbose)
            nt_print(L"[*] Loading component: %s", bypassPath);

        if (nt_inject_dll(pid, bypassPath)) {
            if (verbose)
                nt_print(L"[+] Component loaded.");
        } else {
            if (verbose)
                nt_print(L"[!] Component load failed. Code: %lu", GetLastError());
        }
    }

    /* Step 4: Inject bot extension */
    if (botPath && botPath[0]) {
        if (verbose)
            nt_print(L"[*] Loading extension: %s", botPath);

        if (nt_inject_dll(pid, botPath)) {
            if (verbose)
                nt_print(L"[+] Extension loaded.");
        } else {
            if (verbose)
                nt_print(L"[!] Extension load failed. Code: %lu", GetLastError());
        }
    }

    if (verbose)
        nt_print(L"[✓] Instrumentation active.");

    return 1;
}

int nt_run_injector(LAUNCHER_CONFIG* config)
{
    if (!config) return 0;

    wchar_t selfDir[MAX_PATH];
    nt_get_self_path(selfDir, _countof(selfDir));

    /* Resolve relative paths to absolute */
    wchar_t bypassAbs[MAX_PATH] = {0};
    wchar_t botAbs[MAX_PATH]    = {0};

    if (config->bypassPath[0]) {
        /* Check if absolute path */
        if (config->bypassPath[1] == L':') {
            wcsncpy_s(bypassAbs, _countof(bypassAbs), config->bypassPath, _TRUNCATE);
        } else {
            nt_path_combine(bypassAbs, _countof(bypassAbs), selfDir, config->bypassPath);
        }
    }

    if (config->botPath[0]) {
        if (config->botPath[1] == L':') {
            wcsncpy_s(botAbs, _countof(botAbs), config->botPath, _TRUNCATE);
        } else {
            nt_path_combine(botAbs, _countof(botAbs), selfDir, config->botPath);
        }
    }

    /* Root path fallback — fill empty paths from root */
    if (config->rootPath[0]) {
        if (bypassAbs[0] == L'\0') {
            nt_path_combine(bypassAbs, _countof(bypassAbs),
                            config->rootPath, NTOS_BYPASS_NAME);
        }
        if (botAbs[0] == L'\0') {
            nt_path_combine(botAbs, _countof(botAbs),
                            config->rootPath, NTOS_BOT_NAME);
        }
    }

    int retryCount = 0;
    int maxRetries = config->maxRetries > 0 ? config->maxRetries : 10;

    while (1) {
        /* Wait for target game process */
        unsigned int pid = nt_find_process(NTOS_PROC_NAME);

        if (pid > 0) {
            if (config->verbose)
                nt_print(L"[+] Target located — PID: %u", pid);

            /* Wait for game to fully initialize */
            if (config->injectDelay > 0) {
                if (config->verbose)
                    nt_print(L"[*] Waiting %d ms for initialization...", config->injectDelay);
                Sleep(config->injectDelay);
            }

            /* Inject components */
            nt_inject_once(config->exePath, bypassAbs, botAbs, config->verbose);
            retryCount = 0;

            if (!config->monitor)
                break; /* One-shot mode */
        } else {
            if (config->verbose)
                nt_print(L"[*] Target not found, waiting...");

            if (config->waitForGame) {
                /* Wait for game to start */
                pid = nt_wait_for_process(NTOS_PROC_NAME, 300);
                if (pid > 0) {
                    if (config->verbose)
                        nt_print(L"[+] Game started — PID: %u", pid);
                }
            }

            retryCount++;
            if (retryCount >= maxRetries && !config->monitor)
                break;
        }

        Sleep(2000); /* Check interval for monitoring mode */
    }

    return 1;
}

/* ========================================================================== */
/*  WMAIN ENTRY POINT (Unicode main)                                          */
/* ========================================================================== */

int wmain(int argc, wchar_t* argv[])
{
    /* C7 FIX: Only allocate console when verbose mode */
    int showConsole = 0;
    for (int i = 1; i < argc; i++) {
        if (_wcsicmp(argv[i], L"--verbose") == 0 || _wcsicmp(argv[i], L"-v") == 0) {
            showConsole = 1;
            break;
        }
    }
    for (int i = 1; i < argc; i++) {
        if (_wcsicmp(argv[i], L"--quiet") == 0) {
            showConsole = 0;
            break;
        }
    }

    if (showConsole) {
        AllocConsole();
        FILE* dummy;
        freopen_s(&dummy, "CONOUT$", "w", stdout);
        freopen_s(&dummy, "CONOUT$", "w", stderr);
        freopen_s(&dummy, "CONIN$", "r", stdin);
    }

    SetConsoleTitleW(L"Process Instrumentation Framework");

    LAUNCHER_CONFIG config;
    memset(&config, 0, sizeof(config));

    /* Defaults */
    wcsncpy_s(config.exePath, _countof(config.exePath),
              L"C:\\NTTGame\\KnightOnlineEn\\X3S.exe", _TRUNCATE);
    wcsncpy_s(config.rootPath, _countof(config.rootPath),
              L"C:\\NTTGame\\KnightOnlineEn", _TRUNCATE);
    wcsncpy_s(config.bypassPath, _countof(config.bypassPath),
              NTOS_BYPASS_NAME, _TRUNCATE);
    wcsncpy_s(config.botPath, _countof(config.botPath),
              NTOS_BOT_NAME, _TRUNCATE);

    config.waitForGame  = 1;
    config.autoInject   = 1;
    config.verbose      = 1;
    config.injectDelay  = 5000;  /* 5 sec delay */
    config.monitor      = 1;
    config.maxRetries   = 50;

    /* Parse command line arguments */
    for (int i = 1; i < argc; i++) {
        if (_wcsnicmp(argv[i], L"--game=", 7) == 0) {
            wcsncpy_s(config.exePath, _countof(config.exePath),
                      argv[i] + 7, _TRUNCATE);
        } else if (_wcsnicmp(argv[i], L"--root=", 7) == 0) {
            wcsncpy_s(config.rootPath, _countof(config.rootPath),
                      argv[i] + 7, _TRUNCATE);
        } else if (_wcsnicmp(argv[i], L"--bypass=", 9) == 0) {
            wcsncpy_s(config.bypassPath, _countof(config.bypassPath),
                      argv[i] + 9, _TRUNCATE);
        } else if (_wcsnicmp(argv[i], L"--bot=", 6) == 0) {
            wcsncpy_s(config.botPath, _countof(config.botPath),
                      argv[i] + 6, _TRUNCATE);
        } else if (_wcsicmp(argv[i], L"--once") == 0) {
            config.monitor = 0;
        } else if (_wcsicmp(argv[i], L"--quiet") == 0) {
            config.verbose = 0;
        } else if (_wcsnicmp(argv[i], L"--delay=", 8) == 0) {
            config.injectDelay = _wtoi(argv[i] + 8);
        }
    }

    if (config.verbose) {
        nt_print(L"╔═══════════════════════════════════════════════╗");
        nt_print(L"║    Process Instrumentation Framework v3.0    ║");
        nt_print(L"╚═══════════════════════════════════════════════╝");
        nt_print(L"");
    }

    return nt_run_injector(&config);
}
