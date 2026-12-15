/*
 * ntos_auto_launcher.c — Tek Tıkla Oyun + Yardımcı Başlatıcı
 *
 * Bu launcher:
 *   1. Oyun clientını başlatır
 *   2. Oyunun başlamasını bekler
 *   3. ntoskrnl-ext.dll enjekte eder
 *   4. ntosext.dll enjekte eder
 *   5. Oyun kapanana kadar izler
 *
 * C — Win32 API — Release x86
 */

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "../common/ntos_common.h"

#define NT_AUTO_LAUNCHER_NAME L"KMA Game Helper Auto-Launcher"
#define NT_MAX_PATH 260

/* Auto-launcher configuration */
typedef struct {
    wchar_t koExecPath[NT_MAX_PATH];
    wchar_t koRootPath[NT_MAX_PATH];
    wchar_t bypassDllPath[NT_MAX_PATH];
    wchar_t botDllPath[NT_MAX_PATH];
    int     waitForGame;
    int     verbose;
    int     autoRestart;
    int     restartDelay;
} NT_LAUNCH_CONFIG;

/* Get current module directory */
static int nt_get_self_path(wchar_t* dir, size_t maxLen)
{
    DWORD len = GetModuleFileNameW(NULL, dir, (DWORD)maxLen);
    if (len == 0) return 0;

    wchar_t* lastSlash = wcsrchr(dir, L'\\');
    if (lastSlash) {
        *(lastSlash + 1) = L'\0';
        return 1;
    }
    return 0;
}

/* Combine path + filename */
static int combine_path(wchar_t* out, size_t outLen,
                        const wchar_t* dir, const wchar_t* file)
{
    return _snwprintf_s(out, outLen, _TRUNCATE, L"%s%s", dir, file) > 0;
}

/* Start KO game */
static int start_ko_game(const wchar_t* execPath)
{
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;

    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));

    if (CreateProcessW(execPath, NULL, NULL, NULL, FALSE,
                       CREATE_NEW_CONSOLE, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 1;
    }

    return 0;
}

/* Wait for game client to appear */
static unsigned int wait_for_game(int timeoutSec)
{
    for (int i = 0; i < timeoutSec; i++) {
        unsigned int pid = nt_find_process(NTOS_PROC_NAME);
        if (pid > 0) {
            return pid;
        }
        Sleep(1000);
    }
    return 0;
}

/* Inject DLLs into game process */
static int inject_all(unsigned int pid,
                      const wchar_t* bypassPath,
                      const wchar_t* botPath,
                      int verbose)
{
    if (verbose) {
        printf("[*] Game client found — PID: %u\n", pid);

        /* Find modules */
        unsigned int x3Base = nt_find_module(pid, NTOS_X3_XEM);
        unsigned int x3cBase = nt_find_module(pid, NTOS_XCORONA_XEM);

        if (x3Base) {
            printf("[+] Game module found at 0x%08X\n", x3Base);
        }
        if (x3cBase) {
            printf("[+] xcorona.xem found at 0x%08X\n", x3cBase);
        }
    }

    /* Inject bypass DLL */
    if (bypassPath[0]) {
        if (verbose) printf("[*] Injecting bypass DLL...\n");
        if (nt_inject_dll(pid, bypassPath)) {
            if (verbose) printf("[+] Bypass injected!\n");
        }
    }

    /* Inject bot DLL */
    if (botPath[0]) {
        if (verbose) printf("[*] Injecting bot DLL...\n");
        if (nt_inject_dll(pid, botPath)) {
            if (verbose) printf("[+] Bot injected!\n");
        }
    }

    return 1;
}

/* Wait for game to exit */
static int wait_for_exit(unsigned int pid)
{
    HANDLE hProcess = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!hProcess) return 0;

    DWORD result = WaitForSingleObject(hProcess, INFINITE);
    CloseHandle(hProcess);

    return (result == WAIT_OBJECT_0) ? 1 : 0;
}

/* Run the auto-launcher */
int nt_auto_launcher_main(int argc, wchar_t* argv[])
{
    /* C8 FIX: Only allocate console when --verbose, not always */
    int showConsole = 0;
    for (int i = 1; i < argc; i++) {
        if (_wcsicmp(argv[i], L"--verbose") == 0 || _wcsicmp(argv[i], L"-v") == 0) {
            showConsole = 1;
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

    /* Get current directory */
    wchar_t selfDir[NT_MAX_PATH];
    nt_get_self_path(selfDir, _countof(selfDir));

    /* Set defaults */
    wchar_t koExecPath[NT_MAX_PATH] = L"C:\\NTTGame\\KnightOnlineEn\\X3S.exe";
    wchar_t koRootPath[NT_MAX_PATH] = L"C:\\NTTGame\\KnightOnlineEn";
    wchar_t bypassPath[NT_MAX_PATH] = L"";
    wchar_t botPath[NT_MAX_PATH] = L"";

    /* Resolve relative DLL paths */
    combine_path(bypassPath, _countof(bypassPath), selfDir, L"ntoskrnl-ext.dll");
    combine_path(botPath, _countof(botPath), selfDir, L"ntosext.dll");

    /* Parse command line */
    for (int i = 1; i < argc; i++) {
        if (_wcsnicmp(argv[i], L"--game=", 7) == 0) {
            wcscpy_s(koExecPath, _countof(koExecPath), argv[i] + 7);
        } else if (_wcsnicmp(argv[i], L"--root=", 7) == 0) {
            wcscpy_s(koRootPath, _countof(koRootPath), argv[i] + 7);
        } else if (_wcsnicmp(argv[i], L"--bypass=", 9) == 0) {
            wcscpy_s(bypassPath, _countof(bypassPath), argv[i] + 9);
        } else if (_wcsnicmp(argv[i], L"--bot=", 6) == 0) {
            wcscpy_s(botPath, _countof(botPath), argv[i] + 6);
        } else if (_wcsicmp(argv[i], L"--quiet") == 0) {
            /* Silent mode */
        }
    }

    printf("╔═══════════════════════════════════════════════╗\n");
    printf("║    KO BOT AUTO-LAUNCHER v1.0                ║\n");
    printf("╚═══════════════════════════════════════════════╝\n\n");

    /* Main loop: start game → inject → wait → restart */
    while (1) {
        printf("[*] Starting KO Game...\n");

        /* Start game */
        start_ko_game(koExecPath);

        /* Wait for game to be ready */
        unsigned int pid = wait_for_game(120);
        if (pid == 0) {
            printf("[!] Game did not start within timeout.\n");
            Sleep(10000);
            continue;
        }

        printf("[+] Game started — PID: %u\n", pid);

        /* Wait for game to initialize */
        Sleep(5000);

        /* Inject DLLs */
        inject_all(pid, bypassPath, botPath, 1);

        printf("[+] Bot is active! Press Ctrl+C to exit.\n\n");

        /* Wait for game to exit */
        wait_for_exit(pid);

        printf("[*] Game exited.\n");

        /* Auto-restart */
        Sleep(5000);
    }

    return 0;
}

int wmain(int argc, wchar_t* argv[])
{
    return nt_auto_launcher_main(argc, argv);
}
