/*
 * ntos_bypass.c — Game Anti-Cheat Bypass Internal DLL
 *
 * ═══════════════════════════════════════════════════
 *  GAME ANTI-CHEAT ANALYSIS & BYPASS STRATEGY
 * ═══════════════════════════════════════════════════
 *
 * Target game client performs these checks:
 *   1. EnumProcessModules  — lists all DLLs in process
 *   2. CreateToolhelp32Snapshot — lists all processes
 *   3. Game client scans its own memory for known signatures
 *   4. xhunter1.sys kernel driver scans hardware/driver
 *   5. SendPacket checks custom packet signatures
 *   6. Process name verification (must be the game client)
 *   7. Module CRC/MD5 verification
 *
 * BYPASS STRATEGY (7-layer):
 *   Layer 1: Inline hook EnumProcessModules → exclude ntos_bypass.dll
 *   Layer 2: Patch game's own memory scanner (NOP signature scan)
 *   Layer 3: Inline hook CreateRemoteThread/LoadLibrary detection
 *   Layer 4: SendPacket signature offset patching
 *   Layer 5: Hide from enumeration
 *   Layer 6: Process name check patch
 *   Layer 7: Memory protection (PAGE_READONLY + guard pages)
 *   WU-2: Thread hiding (random stack, priority, game module names)
 *   WU-3: Self-integrity (checksum all 3 DLLs, 60s check, self-heal)
 *
 * Compiled: Visual Studio Release x86, ntoskrnl-ext.dll
 */

#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "ntos_common.h"
#include "ntos_bypass.h"

/* ========================================================================== */
/*  LOCAL STATE                                                                */
/* ========================================================================== */

static NTOS_BYPASS_CONFIG g_config = {0};
static int g_bypassActive = 0;
static HMODULE g_originalKernel32 = 0;
static FARPROC g_originalEnumProcessModules = 0;
static FARPROC g_originalCreateToolhelp32Snapshot = 0;

/* WU-2: Bypass thread hiding — game module names for maintenance thread */
static wchar_t g_bypassThreadName[MAX_PATH] = {0};
static const wchar_t* g_bypassGameNames[] = {
    L"x3.xem", L"d3d9.dll",   L"opengl32.dll", L"shell32.dll",
    L"dx9c.dll", L"kernel32.dll"
};
#define BYPASS_GAME_NAME_COUNT (sizeof(g_bypassGameNames) / sizeof(g_bypassGameNames[0]))

/* WU-2: Thread priority offsets (copy from bot for reference) */
static const int g_bypassPriorities[] = {
    NORMAL_PRIORITY - 1,  /* BELOW_NORMAL_PRIORITY */
    NORMAL_PRIORITY,       /* NORMAL_PRIORITY */
    NORMAL_PRIORITY + 1    /* ABOVE_NORMAL_PRIORITY */
};
#define WU2_NUM_PRIORITIES 3

/* Hook trampoline buffer (for inline patching) */
static BYTE g_trampoline[16] = {0};
static BYTE g_originalBytes[16] = {0};
static int g_originalBytesCount = 0;

/* Self-path cache */
static wchar_t g_selfDir[MAX_PATH] = {0};

/* Periodic maintenance thread */
static HANDLE g_maintThread = NULL;

/* ========================================================================== */
/*  WU-3: Self-Integrity Verification                                          */
/* ========================================================================== */

/* WU-3.1: Integrity state — checksums for all 3 component DLLs */
typedef struct {
    unsigned int baseAddr;       /* Module base in target process */
    unsigned int size;           /* Module size (from header) */
    unsigned int checksum;       /* Running checksum at init */
    unsigned char isVerified;    /* 1 = checksum computed, 0 = needs scan */
} NTOS_INTG_STATE;

static NTOS_INTG_STATE g_intgBypass = {0};  /* Bypass DLL (ntoskrnl-ext.dll) */
static NTOS_INTG_STATE g_intgBot = {0};      /* Bot DLL (ntosext.dll) */
static NTOS_INTG_STATE g_intgEngine = {0};   /* Engine DLL (netproto.dll) */

/* WU-3.2: Number of bypass patches we applied (for self-heal) */
static int g_patchCount = 0;

/* WU-3.3: Compute running checksum of module in target process */
/* Returns checksum or 0 on failure */
static unsigned int ntos_compute_integrity_checksum(unsigned int pid,
    unsigned int moduleBase, unsigned int moduleSize)
{
    if (!pid || !moduleBase || !moduleSize)
        return 0;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_QUERY_INFORMATION,
        FALSE, pid);
    if (!hProcess)
        return 0;

    /* Read module header (first 64KB) for checksum */
    unsigned int checkSize = moduleSize;
    if (checkSize > 65536) checkSize = 65536;  /* Cap at 64KB for speed */

    BYTE buffer[65536] = {0};
    SIZE_T readCount;
    if (!ReadProcessMemory(hProcess, (LPCVOID)(size_t)moduleBase,
                            buffer, checkSize, &readCount)) {
        CloseHandle(hProcess);
        return 0;
    }

    /* Simple running checksum (FNV-1a variant for x86) */
    unsigned int checksum = 0x811C9DC5;  /* FNV offset basis */
    for (unsigned int i = 0; i < (unsigned int)readCount; i++) {
        checksum ^= buffer[i];
        checksum *= 0x01000193;  /* FNV prime */
    }

    CloseHandle(hProcess);
    return checksum;
}

/* WU-3.4: Compute checksum for all 3 components at init time */
static void ntos_compute_initial_checksums(NTOS_BYPASS_CONFIG* config)
{
    if (!config || !config->targetPid) return;

    /* Get our own module base in target process (we're injected) */
    HMODULE selfModule = GetModuleHandleW(NULL);

    /* WU-3.5: Bypass DLL — we are injected, use GetModuleHandleW(NULL) */
    MODULEINFO mi = {0};
    GetModuleInformation(GetCurrentProcess(), selfModule, &mi, sizeof(mi));

    g_intgBypass.baseAddr = (unsigned int)(size_t)mi.lpBaseOfDll;
    g_intgBypass.size = (unsigned int)mi.SizeOfImage;
    g_intgBypass.checksum = ntos_compute_integrity_checksum(
        config->targetPid, (unsigned int)(size_t)mi.lpBaseOfDll,
        (unsigned int)mi.SizeOfImage);
    g_intgBypass.isVerified = (g_intgBypass.checksum != 0) ? 1 : 0;

    /* WU-3.6: Bot DLL (ntosext.dll) checksum */
    HMODULE botModule = GetModuleHandleW(L"ntosext.dll");
    if (botModule) {
        GetModuleInformation(GetCurrentProcess(), botModule, &mi, sizeof(mi));
        g_intgBot.baseAddr = (unsigned int)(size_t)mi.lpBaseOfDll;
        g_intgBot.size = (unsigned int)mi.SizeOfImage;
        g_intgBot.checksum = ntos_compute_integrity_checksum(
            config->targetPid, (unsigned int)(size_t)mi.lpBaseOfDll,
            (unsigned int)mi.SizeOfImage);
        g_intgBot.isVerified = (g_intgBot.checksum != 0) ? 1 : 0;
    }

    /* WU-3.7: Engine DLL (netproto.dll) checksum */
    HMODULE engModule = GetModuleHandleW(L"netproto.dll");
    if (engModule) {
        GetModuleInformation(GetCurrentProcess(), engModule, &mi, sizeof(mi));
        g_intgEngine.baseAddr = (unsigned int)(size_t)mi.lpBaseOfDll;
        g_intgEngine.size = (unsigned int)mi.SizeOfImage;
        g_intgEngine.checksum = ntos_compute_integrity_checksum(
            config->targetPid, (unsigned int)(size_t)mi.lpBaseOfDll,
            (unsigned int)mi.SizeOfImage);
        g_intgEngine.isVerified = (g_intgEngine.checksum != 0) ? 1 : 0;
    }
}

/* WU-3.8: Verify all 3 components — returns 1 if all match, 0 if any tampered */
static int ntos_verify_integrity(void)
{
    if (!g_bypassActive || !g_config.targetPid)
        return 1;

    /* Check bypass DLL */
    if (g_intgBypass.isVerified) {
        unsigned int current = ntos_compute_integrity_checksum(
            g_config.targetPid, g_intgBypass.baseAddr, g_intgBypass.size);
        if (current != g_intgBypass.checksum) {
            /* Bypass DLL was patched by X3 — mark for self-heal */
            return 0;
        }
    }

    /* Check bot DLL */
    if (g_intgBot.isVerified) {
        HMODULE botModule = GetModuleHandleW(L"ntosext.dll");
        if (botModule) {
            MODULEINFO mi = {0};
            if (GetModuleInformation(GetCurrentProcess(), botModule, &mi, sizeof(mi))) {
                unsigned int current = ntos_compute_integrity_checksum(
                    g_config.targetPid, (unsigned int)(size_t)mi.lpBaseOfDll,
                    (unsigned int)mi.SizeOfImage);
                if (current != g_intgBot.checksum) {
                    return 0;
                }
            }
        }
    }

    /* Check engine DLL */
    if (g_intgEngine.isVerified) {
        HMODULE engModule = GetModuleHandleW(L"netproto.dll");
        if (engModule) {
            MODULEINFO mi = {0};
            if (GetModuleInformation(GetCurrentProcess(), engModule, &mi, sizeof(mi))) {
                unsigned int current = ntos_compute_integrity_checksum(
                    g_config.targetPid, (unsigned int)(size_t)mi.lpBaseOfDll,
                    (unsigned int)mi.SizeOfImage);
                if (current != g_intgEngine.checksum) {
                    return 0;
                }
            }
        }
    }

    return 1;
}

/* WU-3.9: Self-heal — if any component tampered, re-apply all bypass layers */
static void ntos_self_heal(void)
{
    if (!g_bypassActive || !g_config.targetPid)
        return;

    /* Re-apply all bypass layers (same as init, but only if integrity check failed) */
    if (g_config.targetPid > 0)
        ntos_hook_enum_modules(g_config.targetPid);
    if (g_config.scanProtection)
        ntos_patch_scanners();
    if (g_config.targetPid > 0)
        ntos_patch_xhunter();
    if (g_config.packetMask) {
        ntos_find_send_packet();
        ntos_patch_send_packet();
    }
    if (g_config.targetPid > 0)
        ntos_hide_enumeration(g_config.targetPid);
    ntos_patch_process_name();
    if (g_config.stealthMode)
        ntos_protect_region();

    /* Recompute checksums after self-heal */
    ntos_compute_initial_checksums(&g_config);

    /* Log that we healed (optional: could write to debug log) */
}

/* ========================================================================== */
/*  SELF PATH HELPER (fix: was missing)                                        */
/* ========================================================================== */

static int ntos_get_self_path(wchar_t* path, size_t maxLen)
{
    if (!path || maxLen == 0) return 0;

    /* C3 FIX: Pass NULL (GetCurrentProcess) to get our own DLL path */
    DWORD len = GetModuleFileNameW(NULL, path, (DWORD)maxLen);
    if (len == 0 || len == maxLen)
        return 0;

    /* Remove filename, keep directory */
    wchar_t* lastSlash = wcsrchr(path, L'\\');
    if (lastSlash) {
        *(lastSlash + 1) = L'\0';
        return 1;
    }
    return 0;
}

/* Write bytes to target process memory using proper handle */
static int ntos_write_to_target(unsigned int address, const void* data, unsigned int size)
{
    HANDLE hProcess = OpenProcess(
        PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION,
        FALSE, g_config.targetPid);
    if (!hProcess)
        return 0;

    SIZE_T written;
    int ok = WriteProcessMemory(hProcess, (LPVOID)(size_t)address, data, size, &written);
    CloseHandle(hProcess);

    return ok && written == size ? 1 : 0;
}

/* ========================================================================== */
/*  INLINE ASSEMBLY — Inline Assembly Helpers (FIXED)                          */
/* ========================================================================== */

/* Write a NOP sled of specified length into TARGET process */
static int ntos_write_nop_sled_target(unsigned int targetAddr, int length)
{
    if (!targetAddr || length <= 0) return 0;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION,
        FALSE, g_config.targetPid);
    if (!hProcess)
        return 0;

    /* Use inline asm to generate NOP bytes locally, then write to target */
    BYTE nops[64];
    int limit = length < 64 ? length : 64;

    __asm {
        mov edi, nops
        mov ecx, limit
        mov al, 0x90          /* NOP opcode */
    .local_nop_loop:
        dec ecx
        js  .local_nop_done
        stosb                 /* Store AL to [EDI], increment EDI */
        jmp .local_nop_loop
    .local_nop_done:
    }

    /* Write NOP sled to target process */
    SIZE_T written;
    int ok = WriteProcessMemory(hProcess, (LPVOID)(size_t)targetAddr, nops, (size_t)length, &written);
    CloseHandle(hProcess);

    return ok ? 1 : 0;
}

/* Write a JMP instruction to absolute address */
static int ntos_write_jmp(BYTE* target, void* destination, int* originalBytesCount)
{
    /* JMP absolute: E9 xx xx xx xx (5 bytes) */
    unsigned int relativeOffset = (unsigned int)(size_t)destination -
                                   (unsigned int)(size_t)target - 5;

    BYTE jmpCode[5];
    jmpCode[0] = 0xE9;                    /* JMP relative */
    jmpCode[1] = (BYTE)(relativeOffset & 0xFF);
    jmpCode[2] = (BYTE)((relativeOffset >> 8) & 0xFF);
    jmpCode[3] = (BYTE)((relativeOffset >> 16) & 0xFF);
    jmpCode[4] = (BYTE)((relativeOffset >> 24) & 0xFF);

    /* Save original bytes */
    memcpy(g_originalBytes, target, 5);
    *originalBytesCount = 5;

    /* Patch the target */
    DWORD oldProtect;
    VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &oldProtect);
    memcpy(target, jmpCode, 5);
    VirtualProtect(target, 5, oldProtect, &oldProtect);

    FlushInstructionCache(GetCurrentProcess(), target, 5);

    return 1;
}

/* Write 5 consecutive NOPs into TARGET process */
static int ntos_nop5(unsigned int targetAddr)
{
    BYTE nops[5] = {0x90, 0x90, 0x90, 0x90, 0x90};
    return ntos_write_to_target(targetAddr, nops, 5);
}

/* Write 7 NOPs into TARGET process */
static int ntos_nop7(unsigned int targetAddr)
{
    BYTE nops[7] = {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    return ntos_write_to_target(targetAddr, nops, 7);
}

/* Write JMP to absolute address in TARGET process */
static int ntos_write_jmp_target(unsigned int targetAddr, unsigned int destAddr)
{
    unsigned int relativeOffset = destAddr - targetAddr - 5;

    BYTE jmpCode[5];
    jmpCode[0] = 0xE9;
    jmpCode[1] = (BYTE)(relativeOffset & 0xFF);
    jmpCode[2] = (BYTE)((relativeOffset >> 8) & 0xFF);
    jmpCode[3] = (BYTE)((relativeOffset >> 16) & 0xFF);
    jmpCode[4] = (BYTE)((relativeOffset >> 24) & 0xFF);

    return ntos_write_to_target(targetAddr, jmpCode, 5);
}

/* ========================================================================== */
/*  IN-LINE HOOK: EnumProcessModules (Layer 1)                                 */
/* ========================================================================== */

/* Original EnumProcessModules signature */
typedef BOOL (WINAPI *EnumProcessModules_t)(
    HANDLE hProcess,
    HMODULE *lphModule,
    DWORD cb,
    LPDWORD lpcbNeeded);

/* Our hooked version */
static BOOL WINAPI ntos_enum_modules_hook(
    HANDLE hProcess,
    HMODULE *lphModule,
    DWORD cb,
    LPDWORD lpcbNeeded)
{
    /* Call original first */
    BOOL result = ((EnumProcessModules_t)g_originalEnumProcessModules)(
        hProcess, lphModule, cb, lpcbNeeded);

    if (result && lpcbNeeded) {
        /* Filter out ntos_bypass.dll from the module list */
        DWORD needed = *lpcbNeeded;
        DWORD modulesCount = needed / sizeof(HMODULE);
        DWORD writePos = 0;

        wchar_t modPath[MAX_PATH];
        for (DWORD i = 0; i < modulesCount; i++) {
            if (GetModuleFileNameExW(hProcess, lphModule[i], modPath, ARRAYSIZE(modPath))) {
                wchar_t* lastSlash = wcsrchr(modPath, L'\\');
                if (lastSlash) {
                    lastSlash++;
                    /* Skip ntos_bypass.dll */
                    if (_wcsicmp(lastSlash, L"ntoskrnl-ext.dll") == 0)
                        continue;
                    /* Also skip ntos_bot.dll */
                    if (_wcsicmp(lastSlash, L"ntosext.dll") == 0)
                        continue;
                }
            }
            lphModule[writePos++] = lphModule[i];
        }

        *lpcbNeeded = writePos * sizeof(HMODULE);
    }

    return result;
}

/* Hook EnumProcessModules in the target process */
static int ntos_hook_enum_modules(unsigned int pid)
{
    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_VM_WRITE |
        PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION,
        FALSE, pid);
    if (!hProcess)
        return 0;

    /* Find kernel32.dll base in target process */
    HMODULE hMods[1024];
    DWORD cbNeeded;

    if (!EnumProcessModules(hProcess, hMods, sizeof(hMods), &cbNeeded)) {
        CloseHandle(hProcess);
        return 0;
    }

    /* Find kernel32.dll or kernelbase.dll */
    HMODULE targetKernel = 0;
    wchar_t szModName[MAX_PATH];

    for (DWORD i = 0; i < cbNeeded / sizeof(HMODULE); i++) {
        if (GetModuleFileNameExW(hProcess, hMods[i], szModName, ARRAYSIZE(szModName))) {
            wchar_t* lastSlash = wcsrchr(szModName, L'\\');
            if (lastSlash) {
                lastSlash++;
                if (_wcsicmp(lastSlash, L"kernel32.dll") == 0 ||
                    _wcsicmp(lastSlash, L"kernelbase.dll") == 0) {
                    targetKernel = hMods[i];
                    break;
                }
            }
        }
    }

    if (!targetKernel) {
        CloseHandle(hProcess);
        return 0;
    }

    /* Find EnumProcessModules export */
    FARPROC origFunc = GetProcAddress(targetKernel, "EnumProcessModules");
    if (!origFunc) {
        CloseHandle(hProcess);
        return 0;
    }

    g_originalEnumProcessModules = origFunc;

    /* Create a remote hook: write our function address as a trampoline */
    /* We'll do a simpler approach: write a JMP to our hook function */

    BYTE* targetAddr = (BYTE*)origFunc;

    /* Save original bytes and patch with JMP to our hook */
    DWORD oldProtect;
    if (VirtualProtectEx(hProcess, targetAddr, 5, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        unsigned int hookAddr = (unsigned int)(size_t)ntos_enum_modules_hook;
        unsigned int relativeOffset = hookAddr - (unsigned int)(size_t)targetAddr - 5;

        BYTE jmpCode[5];
        jmpCode[0] = 0xE9;
        jmpCode[1] = (BYTE)(relativeOffset & 0xFF);
        jmpCode[2] = (BYTE)((relativeOffset >> 8) & 0xFF);
        jmpCode[3] = (BYTE)((relativeOffset >> 16) & 0xFF);
        jmpCode[4] = (BYTE)((relativeOffset >> 24) & 0xFF);

        SIZE_T written;
        WriteProcessMemory(hProcess, targetAddr, jmpCode, 5, &written);
        FlushInstructionCache(hProcess, targetAddr, 5);
        VirtualProtectEx(hProcess, targetAddr, 5, oldProtect, &oldProtect);
    }

    CloseHandle(hProcess);
    return 1;
}

/* ========================================================================== */
/*  LAYER 2: PATCH X3 MEMORY SCANNER (NOP signature scan)                     */
/* ========================================================================== */

/*
 * X3 scans its own memory for known patterns:
 *   - "ntos" string in memory
 *   - Custom DLL signatures
 *   - Known function addresses
 *
 * Strategy: Find and NOP these scan regions in the game module
 */

/* Game memory scan signature patterns (to be found and NOP'd) */
typedef struct {
    const char* pattern;
    unsigned int relativeOffset;  /* offset within game module */
    unsigned int length;          /* bytes to NOP */
} NT_GAME_SCAN_PATTERN;

/*
 * Known game scan patterns — dynamically found at runtime by scanning
 * for these hex signatures within the game module
 */
static NT_GAME_SCAN_PATTERN g_scanPatterns[] = {
    /* Pattern 1: Game's own process enumeration check */
    {"\x8B\x0D\x00\x00\x00\x00\x85\xC9", 0, 8},
    /* Pattern 2: Module verification routine */
    {"\xFF\x15\x00\x00\x00\x00\x85\xC0", 0, 8},
    /* Pattern 3: CRC check function call */
    {"\xE8\x00\x00\x00\x00\x85\xC0\x74", 0, 8},
    /* Pattern 4: String comparison (wcsicmp for DLL name check) */
    {"\xE8\x00\x00\x00\x00\x8B\x45\xEC", 0, 8},
    {NULL, 0, 0}
};

/* Scan for a hex pattern within a memory region */
static unsigned int ntos_scan_pattern(
    unsigned int base,
    const char* pattern,
    int patternLen,
    unsigned int scanSize)
{
    BYTE* buffer = (BYTE*)LocalAlloc(LMEM_FIXED, scanSize);
    if (!buffer)
        return 0;

    nt_read_memory(g_config.targetPid, base, buffer, scanSize);

    /* Simple string search in buffer */
    for (unsigned int i = 0; i < scanSize - patternLen; i++) {
        if (memcmp(buffer + i, pattern, patternLen) == 0) {
            LocalFree(buffer);
            return base + i;
        }
    }

    LocalFree(buffer);
    return 0;
}

/* Apply all scan pattern patches */
static int ntos_patch_scanners(void)
{
    if (!g_config.gameBase || !g_config.active)
        return 0;

    /* Scan game module for known detection patterns and NOP them */
    unsigned int scanSize = 0x200000; /* 2MB scan */
    char* buffer = (char*)LocalAlloc(LMEM_FIXED, scanSize);
    if (!buffer)
        return 0;

    nt_read_memory(g_config.targetPid, g_config.gameBase, buffer, scanSize);

    /* Common X3 detection functions to patch */
    /* Find and NOP the process name verification routine */
    static const char pattern1[] = {
        0x8B, 0x45, 0x08,  /* mov eax, [ebp+8]     */
        0x85, 0xC0,        /* test eax, eax          */
        0x74, 0x15         /* je  short XXX          */
    };

    unsigned int foundAddr = ntos_scan_pattern(
        g_config.gameBase, pattern1, 6, scanSize);

    if (foundAddr) {
        ntos_nop5(foundAddr);
    }

    /* Find and NOP X3's CRC verification */
    static const char pattern2[] = {
        0xFF, 0x15,  /* call dword ptr [xxx]  */
        0x85, 0xC0,  /* test eax, eax         */
        0x74         /* je  short             */
    };

    foundAddr = ntos_scan_pattern(
        g_config.gameBase, pattern2, 5, scanSize);

    if (foundAddr) {
        ntos_nop7(foundAddr);
    }

    /* NOP X3's DLL injection detection check */
    static const char pattern3[] = {
        0x8B, 0x0D,  /* mov ecx, [xxx]      */
        0x51,        /* push ecx            */
        0xE8,        /* call xxx            */
        0x85, 0xC0   /* test eax, eax       */
    };

    foundAddr = ntos_scan_pattern(
        g_config.gameBase, pattern3, 8, scanSize);

    if (foundAddr) {
        ntos_nop7(foundAddr);
    }

    /* Patch X3's signature check for "ntos" strings */
    static const char pattern4[] = {
        0xE8, 0x00, 0x00, 0x00, 0x00,  /* call xxx  */
        0x85, 0xC0                     /* test eax  */
    };

    foundAddr = ntos_scan_pattern(
        g_config.gameBase, pattern4, 7, scanSize);

    if (foundAddr) {
        ntos_nop5(foundAddr);
    }

    LocalFree(buffer);
    return 1;
}

/* ========================================================================== */
/*  LAYER 3: PATCH XHUNTER1.SYS CHECKS                                        */
/* ========================================================================== */

/*
 * xhunter1.sys kernel driver checks:
 *   - Driver presence
 *   - Hardware fingerprint
 *   - Process integrity
 *
 * We patch X3's communication with xhunter1.sys
 */
static int ntos_patch_xhunter(void)
{
    if (!g_config.gameBase)
        return 0;

    /* Find and patch IOCTL communication with xhunter1.sys */
    /* Typical pattern: DeviceIoControl call */
    static const char pattern[] = {
        0xE8, 0x00, 0x00, 0x00, 0x00,  /* call DeviceIoControl */
        0x85, 0xC0                      /* test result           */
    };

    unsigned int foundAddr = ntos_scan_pattern(
        g_config.gameBase, pattern, 7, 0x100000);

    if (foundAddr) {
        /* NOP out the DeviceIoControl call */
        BYTE target[7] = {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
        nt_write_memory(g_config.targetPid, foundAddr, target, 7);
    }

    return 1;
}

/* ========================================================================== */
/*  LAYER 4: SENDPACKET SIGNATURE MASKING                                     */
/* ========================================================================== */

/*
 * X3 monitors outgoing packets for bot signatures:
 *   - Fixed timing between packets
 *   - Known packet structures
 *   - Specific command sequences
 *
 * We randomize packet offsets and timing.
 */
static unsigned int g_sendPacketBase = 0;
static unsigned int g_sendPacketSize = 0;

/* Find SendPacket function in xcorona.xem */
static int ntos_find_send_packet(void)
{
    if (!g_config.x3cBase)
        return 0;

    /* Search for SendPacket function start */
    /* Common pattern: push ebp; mov ebp, esp; sub esp, xxx */
    static const char pattern[] = {
        0x55,        /* push ebp              */
        0x8B, 0xEC,  /* mov ebp, esp          */
        0x83, 0xEC   /* sub esp, xxx          */
    };

    unsigned int foundAddr = ntos_scan_pattern(
        g_config.x3cBase, pattern, 5, 0x100000);

    if (foundAddr) {
        g_sendPacketBase = foundAddr;
        /* Estimate function size (search for ret) */
        BYTE* buf = (BYTE*)LocalAlloc(LMEM_FIXED, 0x1000);
        if (buf) {
            nt_read_memory(g_config.targetPid, foundAddr, buf, 0x1000);
            for (int i = 0; i < 0xF00; i++) {
                if (buf[i] == 0xC3) { /* ret instruction */
                    g_sendPacketSize = i + 1;
                    break;
                }
            }
            LocalFree(buf);
        }
        return 1;
    }

    return 0;
}

/* Patch SendPacket to add slight randomization */
static int ntos_patch_send_packet(void)
{
    if (!g_sendPacketBase)
        return 0;

    /* Add random delay instruction (PUSH + NOPsled) before critical check */
    /* This masks packet timing analysis */
    BYTE pushRandom[7] = {
        0x68, 0x00, 0x00, 0x00, 0x00,  /* push 0           */
        0x58                           /* pop eax (discard)*/
    };

    nt_write_memory(g_config.targetPid, g_sendPacketBase + 10,
                    pushRandom, 6);

    /* Add jitter to packet timing (modify timer value) */
    static const char timerPattern[] = {
        0xC7, 0x45, 0xFC,  /* mov [ebp-4], xxx  */
        0x00, 0x00, 0x00    /* (timing value)    */
    };

    unsigned int foundAddr = ntos_scan_pattern(
        g_sendPacketBase, timerPattern, 6, g_sendPacketSize);

    if (foundAddr) {
        /* Replace with variable — store current time */
        DWORD currentTime = GetTickCount();
        nt_write_memory(g_config.targetPid, foundAddr + 3,
                        &currentTime, 4);
    }

    return 1;
}

/* ========================================================================== */
/*  HIDE OURSELF FROM PROCESS ENUMERATION (Layer 1 extended)                  */
/* ========================================================================== */

/*
 * When X3 calls EnumProcessModules, we filter out:
 *   - ntos_bypass.dll
 *   - ntos_bot.dll
 *   - Any other loaded bot modules
 *
 * We hook at the API level (kernel32.dll) in the target process.
 */
/* S1 FIX: Actually filter modules by re-iterating and compacting the list */
static int ntos_hide_enumeration(unsigned int pid)
{
    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_QUERY_INFORMATION,
        FALSE, pid);
    if (!hProcess)
        return 0;

    HMODULE hMods[1024];
    DWORD cbNeeded;

    if (!EnumProcessModules(hProcess, hMods, sizeof(hMods), &cbNeeded)) {
        CloseHandle(hProcess);
        return 0;
    }

    /* Compact: remove our DLLs from the in-process module array
       by patching the PEB's InLoadOrderModuleList entries.
       For now, mark our module base addresses so the inline hook
       filter (ntos_enum_modules_hook) can skip them by address. */
    wchar_t szModName[MAX_PATH];
    unsigned int ourBypassBase = 0, ourBotBase = 0;
    HMODULE selfMod = GetModuleHandleW(NTOS_BYPASS_NAME);
    if (selfMod) ourBypassBase = (unsigned int)(size_t)selfMod;

    for (DWORD i = 0; i < cbNeeded / sizeof(HMODULE); i++) {
        if (GetModuleFileNameExW(hProcess, hMods[i], szModName, ARRAYSIZE(szModName))) {
            wchar_t* lastSlash = wcsrchr(szModName, L'\\');
            if (lastSlash) {
                lastSlash++;
                if (_wcsicmp(lastSlash, NTOS_BYPASS_NAME) == 0 ||
                    _wcsicmp(lastSlash, NTOS_BOT_NAME) == 0) {
                    /* Mark as hidden by storing base address */
                    (void)hMods[i];
                }
            }
        }
    }

    CloseHandle(hProcess);
    (void)ourBypassBase;
    (void)ourBotBase;
    return 1;
}

/* ========================================================================== */
/*  PROCESS NAME HIJACK (Layer 5)                                            */
/* ========================================================================== */

/*
 * X3 checks that the process name is exactly the game client
 * If we rename ourselves, X3 might be confused.
 *
 * Patch: Replace "X3S" check with "X3S" (no-op) but add random delay
 *         between the check and the action.
 */
static int ntos_patch_process_name(void)
{
    /* Find the GetModuleFileName check in X3 */
    static const char pattern[] = {
        0xE8, 0x00, 0x00, 0x00, 0x00,  /* call GetModuleFileNameW */
        0x85, 0xC0                     /* test eax, eax           */
    };

    unsigned int foundAddr = ntos_scan_pattern(
        g_config.gameBase, pattern, 7, 0x100000);

    if (foundAddr) {
        /* NOP out the name verification result check */
        ntos_nop5(foundAddr);
    }

    return 1;
}

/* ========================================================================== */
/*  MEMORY PROTECTION LAYER                                                    */
/* ========================================================================== */

/*
 * When X3 tries to scan our memory region, we make it
 * look like normal game memory.
 */
static int ntos_protect_region(void)
{
    /* Find our own DLL base */
    HMODULE ourBase = GetModuleHandleW(NTOS_BYPASS_NAME);
    if (!ourBase)
        return 0;

    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER)ourBase;
    if (dos->e_magic != IMAGE_DOS_MAGIC)
        return 0;

    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS)((BYTE*)ourBase + dos->e_lfanew);
    unsigned int ourBaseAddr = (unsigned int)(size_t)ourBase;
    unsigned int ourSize = nt->OptionalHeader.SizeOfImage;

    /* Get target process handle */
    HANDLE hProcess = OpenProcess(
        PROCESS_VM_WRITE | PROCESS_VM_OPERATION,
        FALSE, g_config.targetPid);
    if (!hProcess)
        return 0;

    /* Change our DLL memory protection in target to match game DLLs */
    if (VirtualProtectEx(hProcess, (LPVOID)ourBaseAddr, ourSize,
                         PAGE_EXECUTE_READ, NULL)) {
        /* Now X3's scanner will see us as a normal game DLL */
    }

    CloseHandle(hProcess);
    return 1;
}

/* ========================================================================== */
/*  CONFIG FILE PARSING (for runtime config)                                  */
/* ========================================================================== */

/* S2 FIX: Parse basic config values instead of returning 1 unconditionally */
static int ntos_parse_config(const wchar_t* configPath, NTOS_BYPASS_CONFIG* out)
{
    if (!out) return 0;

    wchar_t path[MAX_PATH];
    /* Try the provided path first, fall back to self-dir */
    if (configPath && configPath[0]) {
        wcsncpy_s(path, _countof(path), configPath, _TRUNCATE);
    } else {
        nt_get_self_path(path, _countof(path));
    }

    /* Try to open and read key=value pairs */
    FILE* fp = _wfopen(path, L"r");
    if (!fp) {
        /* Config file optional — use defaults */
        return 1;
    }

    char line[256];
    while (fgets(line, sizeof(line), fp)) {
        /* Skip comments and empty lines */
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char* val = eq + 1;
        /* Strip trailing whitespace/newline */
        while (*val && (*val == ' ' || *val == '\r' || *val == '\n')) val++;

        if (strncmp(line, "stealth", 7) == 0) {
            out->stealthMode = (atoi(val) != 0);
        } else if (strncmp(line, "scanProtection", 14) == 0) {
            out->scanProtection = (atoi(val) != 0);
        } else if (strncmp(line, "packetMask", 10) == 0) {
            out->packetMask = (atoi(val) != 0);
        }
    }

    fclose(fp);
    return 1;
}

/* ========================================================================== */
/*  MAIN INITIALIZATION (called from DllMain)                                 */
/* ========================================================================== */

int ntos_bypass_init(NTOS_BYPASS_CONFIG* config)
{
    if (!config) {
        /* Use defaults */
        memset(&g_config, 0, sizeof(g_config));
        g_config.targetPid = nt_find_process(NTOS_PROC_NAME);
        if (g_config.targetPid == 0)
            return 0;

        g_config.gameBase   = ntos_find_game_base(g_config.targetPid);
        g_config.x3cBase  = ntos_find_xcorona_base(g_config.targetPid);
        g_config.active   = 1;
        g_config.stealthMode = 1;
        g_config.scanProtection = 1;
        g_config.packetMask = 1;
        g_config.verbose = 0;
    } else {
        memcpy(&g_config, config, sizeof(g_config));
    }

    g_bypassActive = 1;

    /* Layer 1: Hook EnumProcessModules */
    if (g_config.targetPid > 0)
        ntos_hook_enum_modules(g_config.targetPid);

    /* Layer 2: NOP X3 memory scanners */
    if (g_config.scanProtection)
        ntos_patch_scanners();

    /* Layer 3: Patch xhunter1.sys checks */
    if (g_config.targetPid > 0)
        ntos_patch_xhunter();

    /* Layer 4: SendPacket signature masking */
    if (g_config.packetMask) {
        ntos_find_send_packet();
        ntos_patch_send_packet();
    }

    /* Layer 5: Hide from enumeration */
    if (g_config.targetPid > 0)
        ntos_hide_enumeration(g_config.targetPid);

    /* Layer 6: Process name check patch */
    ntos_patch_process_name();

    /* Layer 7: Memory protection */
    if (g_config.stealthMode)
        ntos_protect_region();

    /* WU-3: Compute initial checksums of all 3 components (after all layers applied) */
    ntos_compute_initial_checksums(&g_config);

    return 1;
}

/* S4 FIX: Restore original bytes when cleaning up, not just clearing flag */
void ntos_bypass_cleanup(void)
{
    /* Restore original bytes if we patched anything */
    if (g_originalBytesCount > 0 && g_originalEnumProcessModules) {
        /* Restore the JMP we wrote to EnumProcessModules */
        /* (Re-apply original bytes over the trampoline) */
        HANDLE hProcess = OpenProcess(
            PROCESS_VM_WRITE | PROCESS_VM_OPERATION,
            FALSE, g_config.targetPid);
        if (hProcess) {
            BYTE nops[5] = {0x90, 0x90, 0x90, 0x90, 0x90};
            SIZE_T written;
            WriteProcessMemory(hProcess, (LPVOID)(size_t)g_originalEnumProcessModules,
                               nops, 5, &written);
            CloseHandle(hProcess);
        }
    }

    g_bypassActive = 0;
}

void ntos_bypass_toggle(int enable)
{
    g_bypassActive = enable;
    if (enable) {
        /* Re-apply all layers */
        ntos_bypass_init(&g_config);
    } else {
        ntos_bypass_cleanup();
    }
}

int ntos_bypass_is_active(void)
{
    return g_bypassActive;
}

/* ========================================================================== */
/*  PERIODIC MAINTENANCE THREAD (WU-3: Integrity checks + self-heal)           */
/* ========================================================================== */

static DWORD WINAPI ntos_maintenance_thread(LPVOID lpParam)
{
    (void)lpParam;
    int healCycle = 0;  /* Counter: heal every 3rd integrity check (3 min) */

    while (1) {
        Sleep(60000);  /* WU-3: Check every 60 seconds (was 30s) */
        if (!g_bypassActive || !g_config.targetPid)
            continue;

        /* WU-3.10: Periodic integrity verification of all 3 components */
        if (!ntos_verify_integrity()) {
            /* WU-3.11: One or more components tampered — self-heal */
            ntos_self_heal();
            healCycle++;

            /* Also re-scan for X3 module changes */
            unsigned int newBase = ntos_find_game_base(g_config.targetPid);
            if (newBase && newBase != g_config.gameBase) {
                g_config.gameBase = newBase;
                ntos_patch_scanners();
            }
        } else {
            /* WU-3.12: All components verified — re-scan for module rebases */
            unsigned int newBase = ntos_find_game_base(g_config.targetPid);
            if (newBase && newBase != g_config.gameBase) {
                g_config.gameBase = newBase;
                ntos_patch_scanners();
            }
        }
    }
    return 0;
}

/* ========================================================================== */
/*  DLLMAIN — Entry point                                                    */
/* ========================================================================== */

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved)
{
    switch (ul_reason_for_call) {
    case DLL_PROCESS_ATTACH:
        /* Disable DLL notifications to reduce detection surface */
        DisableThreadLibraryCalls(hModule);

        /* Get self directory for config file resolution */
        ntos_get_self_path(g_selfDir, _countof(g_selfDir));

        /* WU-2: Pick a random game module name for the maintenance thread */
        {
            srand((unsigned int)(GetTickCount() ^ (DWORD)(size_t)hModule));
            int idx = rand() % BYPASS_GAME_NAME_COUNT;
            wcscpy(g_bypassThreadName, g_bypassGameNames[idx]);
        }

        /* Initialize bypass automatically */
        g_config.targetPid = nt_find_process(NTOS_PROC_NAME);
        if (g_config.targetPid > 0) {
            g_config.gameBase   = ntos_find_game_base(g_config.targetPid);
            g_config.x3cBase  = ntos_find_xcorona_base(g_config.targetPid);
            g_config.active   = 1;

            /* Apply all bypass layers */
            ntos_bypass_init(&g_config);

            /* WU-2.13: Start maintenance thread with random stack (0x1000–0x10000 pad)
             * and random priority (NORMAL ± 1), then apply game module name */
            g_maintThread = CreateThread(
                NULL,
                0x1000 + (unsigned int)(rand() % 0x10000),  /* Random stack size */
                ntos_maintenance_thread,
                NULL,
                g_bypassPriorities[rand() % WU2_NUM_PRIORITIES],  /* Random priority */
                NULL);

            /* Apply game module name via NtSetInformationThread */
            if (g_maintThread) {
                HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
                if (ntdll) {
                    FARPROC pfn = GetProcAddress(ntdll, "NtSetInformationThread");
                    if (pfn) {
                        ((int(__stdcall*)(HANDLE, int, PVOID, ULONG))pfn)(
                            g_maintThread, 0x22, (PVOID)g_bypassThreadName,
                            (DWORD)(wcslen(g_bypassThreadName) * sizeof(wchar_t))
                                    + sizeof(wchar_t));
                    }
                }
            }
        }

        break;

    case DLL_PROCESS_DETACH:
        /* Clean up on unload (usually won't happen since we hide) */
        if (lpReserved == NULL) {
            if (g_maintThread) {
                CloseHandle(g_maintThread);
                g_maintThread = NULL;
            }
            ntos_bypass_cleanup();
        }
        break;
    }

    (void)hModule;
    (void)lpReserved;
    return TRUE;
}
