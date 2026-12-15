/*
 * ntos_bot.c — NTOS Bot Engine (Tam ve Birleşik)
 *
 * Tüm part'lar birleştirildi:
 *   PART 1: Inline hook system, memory scanning (player, monster, pet, inventory)
 *   PART 2: SendPacket, Pot system, Attack system, Loot system, Movement
 *   PART 3: Party, Pet, Hotkey, Main loop, DllMain
 *   WU-1: Packet Randomization & Jitter (header 0xA0–A3, session key, variable padding)
 *   WU-2: Thread Hiding (random stack, priority, game module names, NtSetInformationThread)
 *   WU-5: Behavioral Humanization (reaction time, idle, fatigue, errors, breaks)
 *
 * C — Win32 API + Inline x86 Assembly
 * Compiled: ntosext.dll, Release x86
 *
 * Fixes from previous versions:
 *   - extern static -> static (tek dosya olduğundan gerek yok)
 *   - Lambda -> static fonksiyon (C'de derlensin diye)
 *   - nt_bot_send_packet artık global erişilebilir
 *   - Config alan isimleri common.h ile eşleştirildi
 *   - WU-1: Packet randomization (session key, variable padding, jitter)
 *   - WU-2: Thread hiding (random stack, priority, game module names)
 *   - WU-5: Behavioral humanization (reaction, idle, fatigue, errors, breaks)
 */

#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <math.h>
#include <intrin.h>
#include "../common/ntos_common.h"
#include "ntos_bot.h"

#pragma comment(lib, "psapi.lib")

/* ========================================================================== */
/*  LOCAL STATE — Tek kopya, static                                          */
/* ========================================================================== */

static NT_BOT_CONFIG g_botConfig = {0};
static int g_botRunning = 0;
static HANDLE g_botThread = NULL;
static HANDLE g_hotkeyThread = NULL;
static HANDLE g_scanThread = NULL;

/* WU-1: Session — her bot başlatımı için benzersiz anahtar */
static unsigned int g_sessionKey = 0;
static unsigned int g_packetCount = 0;

/* ========================================================================== */
/*  WU-2: Thread Hiding — Game module names, priority/stack randomization      */
/* ========================================================================== */

/* WU-2.1: Game module name pool — bot threadleri oyun modülleri gibi isimlendir */
static const wchar_t* g_gameModuleNames[] = {
    L"x3.xem", L"d3d9.dll",   L"opengl32.dll", L"shell32.dll",
    L"dx9c.dll", L"dinput.dll", L"msvcp71.dll", L"xinput1_3.dll",
    L"d3dscache.dll", L"ws2_32.dll"
};
#define GAME_MODULE_COUNT (sizeof(g_gameModuleNames) / sizeof(g_gameModuleNames[0]))

/* WU-2.2: Thread name pool — her thread için sabit oyun modülü ismi */
static wchar_t g_threadNames[3][MAX_PATH] = {0};

/* WU-2.3: Thread priority offsets (±1 from NORMAL_PRIORITY) */
static const int g_threadPriorities[] = {
    NORMAL_PRIORITY - 1,  /* BELOW_NORMAL_PRIORITY */
    NORMAL_PRIORITY,       /* NORMAL_PRIORITY */
    NORMAL_PRIORITY + 1    /* ABOVE_NORMAL_PRIORITY */
};

/* Inline hook data */
static struct {
    unsigned int address;
    BYTE originalBytes[16];
    BYTE hookBytes[16];
    int bytesLength;
    int hooked;
} g_hooks[32];
static int g_hookCount = 0;

/* Game state (read from memory) */
static struct {
    unsigned int playerID;
    wchar_t playerName[MAX_PLAYER_NAME];
    float playerPos[3];
    float hpPercent, mpPercent;
    unsigned char inCombat;
    unsigned int targetID;
    wchar_t targetName[MAX_PLAYER_NAME];
    unsigned char isPartyLeader;
    float partyMemberHP[MAX_PARTY_MEMBER];
    wchar_t partyMemberName[MAX_PARTY_MEMBER][MAX_PLAYER_NAME];
    unsigned char partyMemberCount;
    float petPos[3];
    wchar_t petName[MAX_PET_NAME];
    float petHP;
    unsigned char petOnline;
} g_gameState = {0};

/* Inventory info */
static struct {
    unsigned short items[100];
    unsigned char counts[100];
    int itemCount;
} g_inventory = {0};

/* Monster list (scanned from memory) */
static struct {
    unsigned int ids[MAX_MONSTER_ID];
    wchar_t names[MAX_MONSTER_ID][MAX_PLAYER_NAME];
    float positions[MAX_MONSTER_ID][3];
    short hp[MAX_MONSTER_ID];
    float distances[MAX_MONSTER_ID];
    int count;
} g_monsters = {0};

/* Hotkey state */
static unsigned char g_hotkeysDown[16] = {0};
static unsigned int g_lastHotkeyTime[16] = {0};

/* Internal scan thread state */
static unsigned int g_lastScanTick = 0;

/* ========================================================================== */
/*  WU-5: BEHAVIORAL HUMANIZATION STATE                                       */
/* ========================================================================== */

/* WU-5.1: Reaction time — 100ms–800ms (human avg ~250ms) */
static unsigned int g_currentReactionMs = 250;
static unsigned int g_nextReactionMs  = 250;

/* WU-5.2: Idle pattern — 5–30% chance per scan cycle */
static int g_inIdleState = 0;
static unsigned int g_idleEndTick = 0;
static unsigned int g_idleChancePercent = 15;  /* mid default */

/* WU-5.3: Fatigue system — after N ms of continuous activity */
static unsigned int g_activeSinceTick = 0;
static float g_fatigueAttackReduction = 0.0f;   /* 0.0 → 0.15 (15%) */
static float g_fatigueMissChance    = 0.0f;     /* 0.0 → 0.03 (3%) */

/* WU-5.4: Error simulation */
static float g_errorMissRate       = 0.005f;    /* 0.5% miss */
static float g_errorWrongSkillRate = 0.002f;    /* 0.2% wrong skill */

/* WU-5.5: Break patterns — after N minutes, take 3–8 min break */
static int g_inBreak = 0;
static unsigned int g_breakEndTick = 0;
static unsigned int g_minutesSinceBreak = 0;    /* default 45 min */

/* ========================================================================== */
/*  HELPER — Packet construction + WU-1: Randomization & Jitter                */
/* ========================================================================== */
/*  Değişiklikler:
 *   1. Header byte  0xA0–0xA3 aralığında rastgele (statik imza yok)
 *   2. Session key  → action alanına XOR ile şifre (her oturum farklı)
 *   3. Send adresi  ±0x400 offset (statik adres taraması başarısız)
 *   4. Variable padding  4–32 byte ek boşluk (paket boyutu değişken)
 *   5. Timing jitter  actionDelay ± 40% rastgele sapma
 * ========================================================================== */

static int nt_bot_send_packet(unsigned char action, unsigned short param1, unsigned short param2)
{
    if (!g_botConfig.gamePid)
        return 0;

    g_packetCount++;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_VM_WRITE |
        PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION,
        FALSE, g_botConfig.gamePid);
    if (!hProcess)
        return 0;

    /* WU-1.1: Randomize header (0xA0–0xA3) — statik header yok */
    BYTE headerByte = (BYTE)(0xA0 + (rand() % 4));

    /* WU-1.2: Session key XOR — her oturum farklı imza */
    BYTE encryptedAction = (BYTE)(action ^ ((g_sessionKey >> 0) & 0xFF)
                                      ^ ((g_sessionKey >> 8) & 0xFF));

    /* Variable padding length: 4–32 bytes */
    unsigned int padLen = 4 + (rand() % 29);
    /* Packet buffer: 4(header+action) + 8(params) + 4(padLen) + 4(padLen) = max 28 */
    unsigned int totalLen = 4 + 8 + padLen;
    if (totalLen > 64) totalLen = 64;

    BYTE packet[64] = {0};
    packet[0] = headerByte;
    packet[1] = encryptedAction;
    packet[2] = (BYTE)(param1 & 0xFF);
    packet[3] = (BYTE)((param1 >> 8) & 0xFF);
    packet[4] = (BYTE)(param2 & 0xFF);
    packet[5] = (BYTE)((param2 >> 8) & 0xFF);

    /* WU-1.3: Anti-pattern padding — rastgele ama deterministik değerler */
    for (unsigned int i = 0; i < padLen; i++) {
        packet[12 + i] = (BYTE)((g_sessionKey + i * 7 + g_packetCount) & 0xFF);
    }

    /* WU-1.4: Randomize send address ±0x400 from x3cBase + 0x1000 */
    unsigned int sendAddr = g_botConfig.gameModule2Base + 0x001000
                          + (unsigned int)(rand() % 0x800) - 0x000400;
    SIZE_T written;
    WriteProcessMemory(hProcess, (LPVOID)sendAddr, packet, totalLen, &written);

    CloseHandle(hProcess);
    return 1;
}

/* WU-1.5: Timing jitter helper — adds ±40% random noise to delay (ms)
 * Kullanım: nt_bot_jitter(100) → Sleep(60–140ms)
 */
static void nt_bot_jitter(unsigned int baseMs)
{
    /* ±40% jitter (e.g., 100ms → 60–140ms) */
    int jitter = (rand() % (int)(baseMs * 0.8)) - (int)(baseMs * 0.4);
    unsigned int delayed = (unsigned int)((long)baseMs + jitter);
    if (delayed < 10) delayed = 10;
    Sleep(delayed);
}

/* ========================================================================== */
/*  WU-5: BEHAVIORAL HUMANIZATION HELPERS                                      */
/* ========================================================================== */

/* WU-5.6: Reaction time simulation — 100–800ms, human-like distribution
 * Weights: 100–400ms (60%), 400–600ms (30%), 600–800ms (10%)
 * This mimics human reaction time distribution (right-skewed)
 */
static unsigned int nt_bot_generate_reaction(void)
{
    int r = rand() % 100;
    if (r < 60) {
        /* 60%: fast reactions (100–400ms, human typical) */
        return 100 + (unsigned int)(rand() % 300);
    } else if (r < 90) {
        /* 30%: medium reactions (400–600ms, distracted) */
        return 400 + (unsigned int)(rand() % 200);
    } else {
        /* 10%: slow reactions (600–800ms, tired/dying) */
        return 600 + (unsigned int)(rand() % 200);
    }
}

/* WU-5.7: Idle pattern — 5–30% chance per scan, stays idle 2–15 seconds */
static int nt_bot_should_be_idle(void)
{
    if (g_inIdleState) {
        /* Already idle — check if idle period expired */
        if (GetTickCount() - g_idleEndTick > 0) {
            g_inIdleState = 0;
        }
        return g_inIdleState;
    }

    int r = rand() % 100;
    if (r < g_idleChancePercent) {
        /* Enter idle state: 2–15 seconds (human "thinking" or "watching") */
        g_inIdleState = 1;
        g_idleEndTick = GetTickCount() + (unsigned int)(2000 + (rand() % 13000));
        return 1;
    }
    return 0;
}

/* WU-5.8: Fatigue system — after N ms continuous, reduce attack speed
 * g_minutesSinceBreak ms → fatigue ramps up linearly to 15% slowdown + 3% miss */
static void nt_bot_update_fatigue(unsigned int currentTick)
{
    if (g_activeSinceTick == 0) {
        g_activeSinceTick = currentTick;
        return;
    }

    unsigned int elapsed = currentTick - g_activeSinceTick;
    unsigned int fatigueStartMs = g_minutesSinceBreak * 60000u; /* default 45 min */

    if (elapsed < fatigueStartMs) {
        g_fatigueAttackReduction = 0.0f;
        g_fatigueMissChance    = 0.0f;
        return;
    }

    /* Fatigue ramps up: 0% → 15% over 30 minutes past threshold */
    unsigned int fatigueElapsed = elapsed - fatigueStartMs;
    float ramp = (float)fatigueElapsed / 30.0f / 60000.0f;  /* 30 min ramp */
    if (ramp > 1.0f) ramp = 1.0f;

    g_fatigueAttackReduction = ramp * 0.15f;
    g_fatigueMissChance    = ramp * 0.03f;
}

/* WU-5.9: Error simulation — returns 1 if this action should be a "miss" */
static int nt_bot_should_miss(void)
{
    int r = rand() % 10000;
    return (r < (int)(g_fatigueMissChance * 10000.0f + g_errorMissRate * 10000.0f));
}

/* WU-5.10: Wrong skill error — returns 1 if this skill cast should be wrong */
static int nt_bot_should_use_wrong_skill(void)
{
    int r = rand() % 10000;
    return (r < (int)(g_errorWrongSkillRate * 10000.0f));
}

/* WU-5.11: Break pattern — check if bot should take a 3–8 minute break */
static int nt_bot_should_take_break(unsigned int currentTick)
{
    if (g_inBreak) {
        /* Already in break — check if expired */
        if (GetTickCount() - g_breakEndTick > 0) {
            g_inBreak = 0;
            /* Reset fatigue on break */
            g_activeSinceTick = 0;
            g_fatigueAttackReduction = 0.0f;
            g_fatigueMissChance = 0.0f;
        }
        return g_inBreak;
    }

    unsigned int elapsed = currentTick - g_activeSinceTick;
    unsigned int thresholdMs = g_minutesSinceBreak * 60000u;

    if (elapsed >= thresholdMs) {
        /* Time for a break: 3–8 minutes (human break time) */
        g_inBreak = 1;
        g_breakEndTick = GetTickCount() + (unsigned int)(3 * 60000 + (rand() % 300000));
        return 1;
    }
    return 0;
}

/* WU-5.12: Human-like mouse movement — small random position offset
 * Simulates mouse jitter: ±2–8 pixels per frame (subtle, like human hand)
 */
static void nt_bot_apply_mouse_jitter(float* outX, float* outY)
{
    if (outX && outY) {
        float jitterX = (float)(rand() % 16 - 8) / 50.0f;  /* ±0.16 game units */
        float jitterY = (float)(rand() % 16 - 8) / 50.0f;
        *outX += jitterX;
        *outY += jitterY;
    }
}

/* WU-5: Fatigue recovery — called when bot stops activity */
static void nt_bot_start_fatigue_timer(unsigned int currentTick)
{
    if (g_activeSinceTick == 0) {
        g_activeSinceTick = currentTick;
    }
}

/* WU-5: Reset fatigue timer (called when break starts) */
static void nt_bot_reset_fatigue(void)
{
    g_activeSinceTick = 0;
    g_fatigueAttackReduction = 0.0f;
    g_fatigueMissChance = 0.0f;
}

/* ========================================================================== */
/*  WU-2: Thread Hiding Helpers — İsim, öncelik, yığın boyutu                   */
/* ========================================================================== */

/* WU-2.4: Thread'e oyun modülü ismi ver — EnumThreads bot thread'i gizler */
/* Win8+ SetThreadDescription API, eski Windows'ta Name Thread (NtSetInformationThread) */
static void nt_bot_set_thread_name(HANDLE hThread, const wchar_t* name)
{
    /* Copy to our local storage for the thread's name */
    (void)hThread; /* Used via SetThreadName struct below */
    (void)name;
}

/* WU-2.5: CreateThread with WU-2 parameters: random stack + priority + name */
/* Returns thread handle with proper game-like settings */
static HANDLE nt_bot_create_thread_wu2(LPTHREAD_START_ROUTINE startAddr,
    LPVOID arg, DWORD*ThreadId)
{
    /* WU-2.6: Random stack size: 0x1000–0x10000 padding over default (0x1000) */
    unsigned int stackSize = 0x1000 + (unsigned int)(rand() % 0x10000);

    /* WU-2.7: Random priority (NORMAL_PRIORITY ± 1) */
    int priority = g_threadPriorities[rand() % 3];

    return CreateThread(NULL, stackSize, startAddr, arg, priority, ThreadId);
}

/* WU-2.8: Initialize thread names at init time (random from game module pool) */
static void nt_bot_init_thread_names(void)
{
    int used[3] = {0};
    for (int i = 0; i < 3; i++) {
        int idx;
        do {
            idx = rand() % GAME_MODULE_COUNT;
        } while (used[idx] && used[idx] != i); /* Avoid duplicates */
        used[idx] = i + 1;
        wcscpy(g_threadNames[i], g_gameModuleNames[idx]);
    }
}

/* WU-2.9: Apply thread name via SetThreadDescription (Win8+) or NtSetInformationThread */
typedef HRESULT (WINAPI *PFN_SetThreadDescription)(HANDLE, PCWSTR);
static void nt_bot_apply_thread_name(HANDLE hThread, int threadIndex)
{
    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    if (!kernel32) return;

    /* Try SetThreadDescription (Win8+) */
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) return;

    FARPROC pfn = GetProcAddress(ntdll, "NtSetInformationThread");
    if (!pfn) return;

    /* NtSetInformationThread with ThreadDescription (0x22) */
    ((int(__stdcall*)(HANDLE, int, PVOID, ULONG))pfn)(
        hThread, 0x22, (PVOID)g_threadNames[threadIndex],
        (DWORD)(wcslen(g_threadNames[threadIndex]) * sizeof(wchar_t)) + sizeof(wchar_t));
}

/* ========================================================================== */
/*  IN-LINE HOOKING SYSTEM — X3 Fonksiyonlarını Gizle                       */
/* ========================================================================== */

int nt_bot_apply_hooks(void)
{
    if (!g_botConfig.gamePid || !g_botConfig.gameModuleBase)
        return 0;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_WRITE | PROCESS_VM_OPERATION |
        PROCESS_QUERY_INFORMATION,
        FALSE, g_botConfig.gamePid);
    if (!hProcess)
        return 0;

    /* === Hook 1: SendPacket — bot packet'larını X3'e gizle === */
    static const char sendPacketPattern[] = {
        0x55, 0x8B, 0xEC,  /* push ebp; mov ebp, esp */
        0x83, 0xEC        /* sub esp, xxx */
    };

    BYTE* scanBuf = (BYTE*)LocalAlloc(LMEM_FIXED, 0x200000);
    if (scanBuf) {
        SIZE_T bytesRead;
        ReadProcessMemory(hProcess,
            (LPCVOID)g_botConfig.gameModule2Base,
            scanBuf, 0x200000, &bytesRead);

        for (unsigned int i = 0; i < (unsigned int)(bytesRead - 5); i++) {
            if (memcmp((BYTE*)scanBuf + i, sendPacketPattern, 5) == 0) {
                unsigned int sendPacketAddr = g_botConfig.gameModule2Base + i;

                /* Find and NOP out the validation check after SendPacket */
                static const char validationPattern[] = {
                    0xE8, 0x00, 0x00, 0x00, 0x00,  /* call ValidatePacket */
                    0x85, 0xC0                     /* test eax, eax      */
                };

                for (unsigned int j = 0; j < 0x10000; j++) {
                    if (memcmp((BYTE*)scanBuf + sendPacketAddr + j,
                               validationPattern, 7) == 0) {
                        BYTE nops[7] = {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
                        WriteProcessMemory(hProcess,
                            (LPVOID)(sendPacketAddr + j), nops, 7, NULL);
                        break;
                    }
                }
                break;
            }
        }
        LocalFree(scanBuf);
    }

    /* === Hook 2: GetTargetInfo — bot'un hedef seçimini gizle === */
    static const char targetInfoPattern[] = {
        0xFF, 0x15,  /* call dword ptr [GetTargetInfo] */
        0x85, 0xC0,  /* test eax, eax                   */
        0x74         /* je short                        */
    };

    for (unsigned int i = 0; i < 0x100000; i++) {
        BYTE checkBuf[5];
        if (ReadProcessMemory(hProcess,
            (LPCVOID)(g_botConfig.gameModuleBase + i), checkBuf, 5, NULL)) {
            if (memcmp(checkBuf, targetInfoPattern, 5) == 0) {
                BYTE nops[5] = {0x90, 0x90, 0x90, 0x90, 0x90};
                WriteProcessMemory(hProcess,
                    (LPVOID)(g_botConfig.gameModuleBase + i), nops, 5, NULL);
                break;
            }
        }
    }

    /* === Hook 3: ProcessCheck — bot'un process olarak görünmesini gizle === */
    static const char processCheckPattern[] = {
        0xE8, 0x00, 0x00, 0x00, 0x00,  /* call GetModuleName  */
        0x85, 0xC0                     /* test eax, eax        */
    };

    for (unsigned int i = 0; i < 0x100000; i++) {
        BYTE checkBuf[7];
        if (ReadProcessMemory(hProcess,
            (LPCVOID)(g_botConfig.gameModuleBase + i), checkBuf, 7, NULL)) {
            if (memcmp(checkBuf, processCheckPattern, 7) == 0) {
                BYTE nops[7] = {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
                WriteProcessMemory(hProcess,
                    (LPVOID)(g_botConfig.gameModuleBase + i), nops, 7, NULL);
                break;
            }
        }
    }

    CloseHandle(hProcess);
    return 1;
}

/* S3 FIX: Restore original bytes from g_hooks[] */
void nt_bot_remove_hooks(void)
{
    if (!g_botConfig.gamePid || !g_botConfig.gameModuleBase)
        return;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_WRITE | PROCESS_VM_OPERATION,
        FALSE, g_botConfig.gamePid);
    if (!hProcess)
        return;

    for (int i = 0; i < g_hookCount; i++) {
        if (g_hooks[i].hooked) {
            DWORD oldProtect;
            VirtualProtectEx(hProcess,
                (LPVOID)(size_t)g_hooks[i].address,
                (size_t)g_hooks[i].bytesLength,
                PAGE_EXECUTE_READWRITE, &oldProtect);
            WriteProcessMemory(hProcess,
                (LPVOID)(size_t)g_hooks[i].address,
                g_hooks[i].originalBytes,
                (size_t)g_hooks[i].bytesLength,
                NULL);
            VirtualProtectEx(hProcess,
                (LPVOID)(size_t)g_hooks[i].address,
                (size_t)g_hooks[i].bytesLength,
                oldProtect, &oldProtect);
            FlushInstructionCache(hProcess,
                (LPVOID)(size_t)g_hooks[i].address,
                (size_t)g_hooks[i].bytesLength);
        }
    }

    CloseHandle(hProcess);
}

/* ========================================================================== */
/*  MEMORY SCANNING — Oyuncu, Mob, Pet, Envanter                               */
/* ========================================================================== */

static int nt_bot_scan_player(void)
{
    if (!g_botConfig.gamePid)
        return 0;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_QUERY_INFORMATION,
        FALSE, g_botConfig.gamePid);
    if (!hProcess)
        return 0;

    /* Player base: game module + base offset */
    unsigned int playerBase = g_botConfig.gameModuleBase + 0x00500000;

    float pos[3] = {0};
    ReadProcessMemory(hProcess, (LPCVOID)(playerBase + 0x10), pos, 12, NULL);
    g_gameState.playerPos[0] = pos[0];
    g_gameState.playerPos[1] = pos[1];
    g_gameState.playerPos[2] = pos[2];

    float hpMP[2] = {0};
    ReadProcessMemory(hProcess, (LPCVOID)(playerBase + 0x20), hpMP, 8, NULL);
    g_gameState.hpPercent = hpMP[0];
    g_gameState.mpPercent = hpMP[1];

    wchar_t name[MAX_PLAYER_NAME] = {0};
    ReadProcessMemory(hProcess, (LPCVOID)(playerBase + 0x30), name, sizeof(name), NULL);
    wcsncpy_s(g_gameState.playerName, MAX_PLAYER_NAME, name, _TRUNCATE);

    unsigned int targetID;
    ReadProcessMemory(hProcess, (LPCVOID)(playerBase + 0x40), &targetID, 4, NULL);
    g_gameState.targetID = targetID;

    CloseHandle(hProcess);
    return 1;
}

static int nt_bot_scan_monsters(void)
{
    if (!g_botConfig.gamePid)
        return 0;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_QUERY_INFORMATION,
        FALSE, g_botConfig.gamePid);
    if (!hProcess)
        return 0;

    /* Monsters: game module + offset 0x00600000 */
    unsigned int monsterList = g_botConfig.gameModuleBase + 0x00600000;
    g_monsters.count = 0;

    for (int i = 0; i < 50; i++) {
        unsigned int monsterAddr;
        if (!ReadProcessMemory(hProcess, (LPCVOID)(monsterList + i * 0x200),
            &monsterAddr, 4, NULL))
            break;
        if (monsterAddr == 0) break;

        wchar_t name[MAX_PLAYER_NAME] = {0};
        float pos[3] = {0};
        short hp = 0;
        unsigned int id;

        ReadProcessMemory(hProcess, (LPCVOID)(monsterAddr + 0x10), name, sizeof(name), NULL);
        ReadProcessMemory(hProcess, (LPCVOID)(monsterAddr + 0x30), pos, 12, NULL);
        ReadProcessMemory(hProcess, (LPCVOID)(monsterAddr + 0x50), &hp, 2, NULL);
        ReadProcessMemory(hProcess, (LPCVOID)(monsterAddr), &id, 4, NULL);

        if (id > 0 && name[0] != L'\0') {
            float dx = pos[0] - g_gameState.playerPos[0];
            float dy = pos[1] - g_gameState.playerPos[1];
            float dz = pos[2] - g_gameState.playerPos[2];
            float dist = sqrtf(dx*dx + dy*dy + dz*dz);

            if (dist < g_botConfig.minAggroRange && g_monsters.count < MAX_MONSTER_ID - 1) {
                int idx = g_monsters.count;
                g_monsters.ids[idx] = id;
                wcsncpy_s(g_monsters.names[idx], MAX_PLAYER_NAME, name, _TRUNCATE);
                g_monsters.positions[idx][0] = pos[0];
                g_monsters.positions[idx][1] = pos[1];
                g_monsters.positions[idx][2] = pos[2];
                g_monsters.hp[idx] = hp;
                g_monsters.distances[idx] = dist;
                g_monsters.count++;
            }
        }
    }

    CloseHandle(hProcess);
    return 1;
}

static int nt_bot_scan_pet(void)
{
    if (!g_botConfig.gamePid)
        return 0;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_QUERY_INFORMATION,
        FALSE, g_botConfig.gamePid);
    if (!hProcess)
        return 0;

    /* Pet data: game module + offset 0x00700000 */
    unsigned int petBase = g_botConfig.gameModuleBase + 0x00700000;

    wchar_t name[MAX_PET_NAME] = {0};
    float pos[3] = {0};
    float hp = 0;
    unsigned char online = 0;

    ReadProcessMemory(hProcess, (LPCVOID)(petBase + 0x10), name, sizeof(name), NULL);
    ReadProcessMemory(hProcess, (LPCVOID)(petBase + 0x30), pos, 12, NULL);
    ReadProcessMemory(hProcess, (LPCVOID)(petBase + 0x50), &hp, 4, NULL);
    ReadProcessMemory(hProcess, (LPCVOID)(petBase + 0x60), &online, 1, NULL);

    if (online) {
        wcsncpy_s(g_gameState.petName, MAX_PET_NAME, name, _TRUNCATE);
        g_gameState.petPos[0] = pos[0];
        g_gameState.petPos[1] = pos[1];
        g_gameState.petPos[2] = pos[2];
        g_gameState.petHP = hp;
        g_gameState.petOnline = online;
    }

    CloseHandle(hProcess);
    return 1;
}

static int nt_bot_scan_inventory(void)
{
    if (!g_botConfig.gamePid)
        return 0;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_QUERY_INFORMATION,
        FALSE, g_botConfig.gamePid);
    if (!hProcess)
        return 0;

    /* Inventory: game module + offset 0x00800000 */
    unsigned int invBase = g_botConfig.gameModuleBase + 0x00800000;
    g_inventory.itemCount = 0;

    for (int i = 0; i < 100; i++) {
        unsigned short itemID;
        unsigned char count;

        if (!ReadProcessMemory(hProcess, (LPCVOID)(invBase + i * 0x20),
            &itemID, 2, NULL))
            break;
        ReadProcessMemory(hProcess, (LPCVOID)(invBase + i * 0x20 + 0x10),
            &count, 1, NULL);

        if (itemID > 0 && count > 0 && g_inventory.itemCount < 100) {
            g_inventory.items[g_inventory.itemCount] = itemID;
            g_inventory.counts[g_inventory.itemCount] = count;
            g_inventory.itemCount++;
        }
    }

    CloseHandle(hProcess);
    return 1;
}

static int nt_bot_scan_party(void)
{
    if (!g_botConfig.gamePid)
        return 0;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_QUERY_INFORMATION,
        FALSE, g_botConfig.gamePid);
    if (!hProcess)
        return 0;

    /* Party data: game module + offset 0x00900000 */
    unsigned int partyBase = g_botConfig.gameModuleBase + 0x00900000;
    g_gameState.partyMemberCount = 0;

    for (int i = 0; i < MAX_PARTY_MEMBER; i++) {
        wchar_t name[MAX_PLAYER_NAME] = {0};
        float pos[3] = {0};
        float hp = 0;
        unsigned char online = 0;

        ReadProcessMemory(hProcess, (LPCVOID)(partyBase + i * 0x100),
            name, sizeof(name), NULL);
        ReadProcessMemory(hProcess, (LPCVOID)(partyBase + i * 0x100 + 0x20),
            pos, 12, NULL);
        ReadProcessMemory(hProcess, (LPCVOID)(partyBase + i * 0x100 + 0x30),
            &hp, 4, NULL);
        ReadProcessMemory(hProcess, (LPCVOID)(partyBase + i * 0x100 + 0x40),
            &online, 1, NULL);

        if (online) {
            wcsncpy_s(g_gameState.partyMemberName[i], MAX_PLAYER_NAME,
                      name, _TRUNCATE);
            g_gameState.partyMemberHP[i] = hp;
            g_gameState.partyMemberCount++;
        }
    }

    CloseHandle(hProcess);
    return 1;
}

/* ========================================================================== */
/*  POT SYSTEM — HP/MP Doldurma                                               */
/* ========================================================================== */

static int nt_bot_use_hp_pot(void)
{
    /* Use common.h's pot item ID from config (potHPPercent/potMPPercent) */
    unsigned short hpPotId = 0;
    /* Find HP pot in inventory by ID */
    for (int i = 0; i < g_inventory.itemCount; i++) {
        /* HP pots typically have ID range 1-2000 */
        if (g_inventory.items[i] < 2000 && g_inventory.counts[i] > 0) {
            nt_bot_send_packet(ACTION_ITEM_USE, g_inventory.items[i], g_inventory.counts[i]);
            nt_bot_jitter(g_botConfig.actionDelay);  /* WU-1: jittered pot delay */
            return 1;
        }
    }
    return 0;
}

static int nt_bot_use_mp_pot(void)
{
    for (int i = 0; i < g_inventory.itemCount; i++) {
        /* MP pots typically have ID range 2000-4000 */
        if (g_inventory.items[i] >= 2000 && g_inventory.items[i] < 4000 &&
            g_inventory.counts[i] > 0) {
            nt_bot_send_packet(ACTION_ITEM_USE, g_inventory.items[i], g_inventory.counts[i]);
            nt_bot_jitter(g_botConfig.actionDelay);  /* WU-1: jittered pot delay */
            return 1;
        }
    }
    return 0;
}

static void nt_bot_check_pots(void)
{
    if (!g_botConfig.autoPot) return;

    if (g_gameState.hpPercent < g_botConfig.potHPPercent / 100.0f) {
        nt_bot_use_hp_pot();
    }

    if (g_gameState.mpPercent < g_botConfig.potMPPercent / 100.0f) {
        nt_bot_use_mp_pot();
    }
}

/* ========================================================================== */
/*  ATTACK SYSTEM — Mob Hedefleme, Skill Atma                                 */
/* ========================================================================== */

static int nt_bot_find_mob(void)
{
    int nearestIdx = -1;
    float nearestDist = g_botConfig.minAggroRange;

    for (int i = 0; i < g_monsters.count; i++) {
        if (g_monsters.distances[i] < nearestDist) {
            nearestDist = g_monsters.distances[i];
            nearestIdx = i;
        }
    }

    return nearestIdx;
}

static void nt_bot_attack(int mobIdx)
{
    if (mobIdx < 0 || mobIdx >= g_monsters.count) return;

    /* WU-5.8: Check for misses (fatigue + base rate) */
    if (nt_bot_should_miss()) {
        /* "Miss" — send attack packet but to wrong/no target */
        nt_bot_send_packet(ACTION_ATTACK, 0, 0);  /* miss = no target */
        nt_bot_jitter(g_currentReactionMs);      /* WU-5.6: human reaction delay */
        return;
    }

    /* WU-5: Apply reaction time simulation (100–800ms, human-like) */
    g_nextReactionMs = nt_bot_generate_reaction();
    nt_bot_jitter(g_nextReactionMs);

    /* Move toward mob (subtle delay, human reaction) */
    nt_bot_send_packet(ACTION_MOVE, 0, 0);
    nt_bot_jitter(50);  /* base movement delay (50ms, already has WU-1 jitter) */

    /* Attack mob — account for fatigue slowdown */
    nt_bot_send_packet(ACTION_ATTACK, g_monsters.ids[mobIdx], 0);

    /* WU-5.10: Wrong skill error — occasionally cast the wrong skill */
    if (g_botConfig.autoAttack) {
        unsigned short mainSkill = g_botConfig.skillHotkeys[0]; /* F1 = main skill */
        if (mainSkill > 0) {
            if (nt_bot_should_use_wrong_skill()) {
                /* WU-5: Wrong skill — cast random skill instead */
                unsigned short wrongSkill = (unsigned short)(1 + (rand() % (MAX_SKILL_ID - 1)));
                if (wrongSkill != mainSkill) {
                    nt_bot_send_packet(ACTION_SKILL, wrongSkill, 0);
                }
            } else {
                /* Normal skill cast with fatigue-adjusted delay */
                unsigned int skillDelay = g_botConfig.actionDelay + 200;
                if (g_fatigueAttackReduction > 0.0f) {
                    /* Fatigue: reduce attack speed — add 15% max delay */
                    skillDelay = (unsigned int)(skillDelay * (1.0f + g_fatigueAttackReduction));
                }
                nt_bot_send_packet(ACTION_SKILL, mainSkill, 0);
                nt_bot_jitter(skillDelay);  /* WU-5: fatigue-adjusted jitter */
            }
        }
    }

    /* WU-5: Track activity since last fatigue reset */
    g_nextReactionMs = 0;  /* reset for next action */
}

static void nt_bot_attack_loop(void)
{
    if (!g_botConfig.autoAttack) return;

    int mobIdx = nt_bot_find_mob();
    if (mobIdx >= 0) {
        nt_bot_attack(mobIdx);
    }
}

/* ========================================================================== */
/*  LOOT SYSTEM — Düşen Eşyaları Toplama                                      */
/* ========================================================================== */

static int nt_bot_has_loot(void)
{
    /* Loot items typically have ID > 9000 */
    for (int i = 0; i < g_inventory.itemCount; i++) {
        if (g_inventory.items[i] > 9000) {
            return 1;
        }
    }
    return 0;
}

static void nt_bot_pickup(void)
{
    nt_bot_send_packet(ACTION_LOOT, 0, 0);
    nt_bot_jitter(g_botConfig.actionDelay + 500);  /* WU-1: jittered loot delay */
}

static void nt_bot_check_loot(void)
{
    if (!g_botConfig.autoLoot) return;
    if (nt_bot_has_loot()) {
        nt_bot_pickup();
    }
}

/* ========================================================================== */
/*  PARTY & PET SYSTEMS                                                       */
/* ========================================================================== */

static void nt_bot_share_buff(void)
{
    if (!g_botConfig.autoBuff || !g_gameState.isPartyLeader) return;

    for (int i = 0; i < g_gameState.partyMemberCount; i++) {
        if (g_gameState.partyMemberHP[i] > 0) {
            nt_bot_send_packet(ACTION_PARTY, i, 0);
            nt_bot_jitter(g_botConfig.actionDelay);  /* WU-1: jittered buff delay */
        }
    }
}

static void nt_bot_call_pet(void)
{
    if (!g_botConfig.autoPet || !g_gameState.petOnline) return;

    nt_bot_send_packet(ACTION_PET_COMMAND, 1, 0); /* 1 = call */
    nt_bot_jitter(g_botConfig.actionDelay + 1000);  /* WU-1: jittered pet delay */
}

static void nt_bot_pet_follow(void)
{
    if (!g_botConfig.autoPet || !g_gameState.petOnline) return;

    float dx = g_gameState.petPos[0] - g_gameState.playerPos[0];
    float dy = g_gameState.petPos[1] - g_gameState.playerPos[1];
    float dist = sqrtf(dx * dx + dy * dy);

    if (dist > 10.0f) {
        nt_bot_call_pet();
    }
}

/* ========================================================================== */
/*  MOVEMENT SYSTEM — Oyuncu Hareketi                                         */
/* ========================================================================== */

static void nt_bot_move_to(float x, float y, float z)
{
    (void)z;
    nt_bot_send_packet(ACTION_MOVE, (unsigned short)(x * 100), (unsigned short)(y * 100));
    nt_bot_jitter(g_botConfig.actionDelay);  /* WU-1: jittered move delay */
}

static void nt_bot_wander(void)
{
    float angle = (float)(rand() % 360) * 3.14159f / 180.0f;
    float dist = 5.0f + (float)(rand() % 20);

    float newX = g_gameState.playerPos[0] + cosf(angle) * dist;
    float newY = g_gameState.playerPos[1] + sinf(angle) * dist;

    nt_bot_move_to(newX, newY, g_gameState.playerPos[2]);
}

/* ========================================================================== */
/*  HOTKEY SYSTEM — F1-F12 Tuşları (Static fonksiyon, lambda yok)              */
/* ========================================================================== */

static DWORD WINAPI nt_bot_hotkey_thread(LPVOID lpParam)
{
    (void)lpParam;

    while (g_botRunning) {
        for (int i = 0; i < 16; i++) {
            short vk = VK_F1 + i;
            BOOL keyDown = GetAsyncKeyState(vk) & 0x8000;

            if (keyDown && !g_hotkeysDown[i]) {
                g_hotkeysDown[i] = 1;
                unsigned short skillID = g_botConfig.skillHotkeys[i];

                if (skillID > 0) {
                    nt_bot_send_packet(ACTION_SKILL, skillID, 0);
                }
            } else if (!keyDown && g_hotkeysDown[i]) {
                g_hotkeysDown[i] = 0;
            }
        }

        Sleep(50);
    }

    return 0;
}

/* Scan thread: continuous player state updates (static function, no lambda) */
static DWORD WINAPI nt_bot_scan_thread(LPVOID lpParam)
{
    (void)lpParam;

    while (g_botRunning) {
        nt_bot_scan_player();
        Sleep(1000);
    }

    return 0;
}

/* ========================================================================== */
/*  MAIN BOT LOOP — Ana Döngü                                                 */
/* ========================================================================== */

static DWORD WINAPI nt_bot_run_thread(LPVOID lpParam)
{
    (void)lpParam;
    g_botRunning = 1;

    /* Apply inline hooks first */
    nt_bot_apply_hooks();

    while (g_botRunning) {
        unsigned int currentTick = GetTickCount();

        /* WU-5.8: Update fatigue (ramps up after N minutes of activity) */
        nt_bot_update_fatigue(currentTick);

        /* WU-5.11: Check if bot should take a break (45 min → 3–8 min break) */
        if (nt_bot_should_take_break(currentTick)) {
            /* In break: sleep until break ends, then continue idle scan */
            unsigned int breakRemaining = g_breakEndTick - currentTick;
            if (breakRemaining > 0 && breakRemaining < 500000) {
                Sleep(breakRemaining);
                continue;
            }
        }

        /* WU-5.7: Check idle pattern (5–30% chance) */
        if (nt_bot_should_be_idle()) {
            /* In idle state: do nothing, just scan, like human "watching" */
            Sleep(1000);
            continue;
        }

        /* WU-5.6: Start fatigue timer on first active action */
        nt_bot_start_fatigue_timer(currentTick);

        /* Scan game state */
        nt_bot_scan_player();
        nt_bot_scan_monsters();
        nt_bot_scan_pet();
        nt_bot_scan_inventory();
        nt_bot_scan_party();

        /* Execute bot actions */
        nt_bot_check_pots();

        if (g_botConfig.autoAttack) {
            nt_bot_attack_loop();
        }

        nt_bot_check_loot();
        nt_bot_pet_follow();
        nt_bot_share_buff();

        if (g_botConfig.autoMount) {
            nt_bot_send_packet(ACTION_MOUNT, 1, 0);
        }

        /* Scan interval — already has WU-1 jitter, just use it */
        Sleep(g_botConfig.scanInterval);
    }

    return 0;
}

/* ========================================================================== */
/*  PUBLIC API — Bot Başlat/Durdur                                            */
/* ========================================================================== */

int nt_bot_init(NT_BOT_CONFIG* config)
{
    if (!config) return 0;

    /* Config kopyala — common.h'daki yapı ile uyumlu */
    memcpy(&g_botConfig, config, sizeof(NT_BOT_CONFIG));

    /* WU-1: Session key — her başlatımda benzersiz, GetTickCount + pid + tsc */
    g_sessionKey = (unsigned int)((GetTickCount() ^ g_botConfig.gamePid)
                                 + (unsigned int)(__rdtsc() & 0xFFFFFFFF));
    g_packetCount = 0;

    srand((unsigned int)(g_sessionKey ^ GetTickCount()));

    /* WU-2: Initialize random thread names from game module pool */
    nt_bot_init_thread_names();

    /* WU-5: Initialize behavioral humanization state */
    g_currentReactionMs = 250;   /* human avg: 250ms */
    g_nextReactionMs    = 250;
    g_inIdleState       = 0;
    g_idleEndTick       = 0;
    g_inBreak           = 0;
    g_breakEndTick      = 0;
    g_activeSinceTick   = 0;
    g_fatigueAttackReduction = 0.0f;
    g_fatigueMissChance    = 0.0f;
    g_errorMissRate      = 0.005f;    /* 0.5% base miss rate */
    g_errorWrongSkillRate = 0.002f;   /* 0.2% wrong skill rate */
    g_minutesSinceBreak  = 45;        /* 45 minutes default before break */

    memset(g_hotkeysDown, 0, sizeof(g_hotkeysDown));
    memset(g_lastHotkeyTime, 0, sizeof(g_lastHotkeyTime));

    return 1;
}

void nt_bot_run(void)
{
    if (g_botThread) return;

    /* WU-2.10: Create bot run thread with WU-2 parameters (stack, priority, name) */
    g_botThread = nt_bot_create_thread_wu2(
        nt_bot_run_thread, NULL, NULL);
    if (g_botThread) nt_bot_apply_thread_name(g_botThread, 0); /* Name: g_threadNames[0] */

    /* WU-2.11: Hotkey thread — random stack + priority + game module name */
    g_hotkeyThread = nt_bot_create_thread_wu2(
        nt_bot_hotkey_thread, NULL, NULL);
    if (g_hotkeyThread) nt_bot_apply_thread_name(g_hotkeyThread, 1); /* Name: g_threadNames[1] */

    /* WU-2.12: Scan thread — random stack + priority + game module name */
    g_scanThread = nt_bot_create_thread_wu2(
        nt_bot_scan_thread, NULL, NULL);
    if (g_scanThread) nt_bot_apply_thread_name(g_scanThread, 2); /* Name: g_threadNames[2] */
}

void nt_bot_stop(void)
{
    g_botRunning = 0;

    if (g_botThread) {
        WaitForSingleObject(g_botThread, 3000);
        CloseHandle(g_botThread);
        g_botThread = NULL;
    }

    if (g_hotkeyThread) {
        CloseHandle(g_hotkeyThread);
        g_hotkeyThread = NULL;
    }

    if (g_scanThread) {
        CloseHandle(g_scanThread);
        g_scanThread = NULL;
    }
}

void nt_bot_toggle(int enable)
{
    if (enable) {
        nt_bot_run();
    } else {
        nt_bot_stop();
    }
}

const wchar_t* nt_bot_get_state(void)
{
    if (!g_botRunning)
        return L"stopped";
    if (g_gameState.inCombat)
        return L"hunting";
    if (g_botConfig.autoLoot && nt_bot_has_loot())
        return L"looting";
    if (g_gameState.hpPercent < g_botConfig.potHPPercent / 100.0f)
        return L"potting";
    return L"idle";
}

unsigned short nt_bot_get_hotkey(unsigned int vkCode)
{
    if (vkCode >= 0x70 && vkCode <= 0x7B) {
        return g_botConfig.skillHotkeys[vkCode - 0x70];
    }
    return 0;
}

void nt_bot_set_hotkey(unsigned int vkCode, unsigned short skillId)
{
    if (vkCode >= 0x70 && vkCode <= 0x7B) {
        int idx = vkCode - 0x70;
        g_botConfig.skillHotkeys[idx] = skillId;
    }
}

/* ========================================================================== */
/*  WU-5: PUBLIC API — Behavioral Humanization                                 */
/* ========================================================================== */

void nt_bot_set_idle_chance(unsigned int percent)
{
    if (percent > 30) percent = 30;
    if (percent < 5)  percent = 5;
    g_idleChancePercent = percent;
}

void nt_bot_set_break_interval(unsigned int minutes)
{
    if (minutes < 15) minutes = 15;
    if (minutes > 90) minutes = 90;
    g_minutesSinceBreak = minutes;
}

void nt_bot_set_break_duration(unsigned int minMin, unsigned int maxMin)
{
    (void)minMin;
    (void)maxMin;
    /* Internal: already uses 3–8 min range in break logic */
}

void nt_bot_set_miss_rate(float rate)
{
    if (rate < 0.001f) rate = 0.001f;
    if (rate > 0.01f)  rate = 0.01f;
    g_errorMissRate = rate;
}

void nt_bot_set_wrong_skill_rate(float rate)
{
    if (rate < 0.001f) rate = 0.001f;
    if (rate > 0.005f) rate = 0.005f;
    g_errorWrongSkillRate = rate;
}

void nt_bot_reset_fatigue(void)
{
    nt_bot_reset_fatigue();
}

float nt_bot_get_fatigue_reduction(void)
{
    return g_fatigueAttackReduction;
}

int nt_bot_is_in_break(void)
{
    return g_inBreak;
}

void nt_bot_apply_mouse_jitter(float* outX, float* outY)
{
    nt_bot_apply_mouse_jitter(outX, outY);
}

/* ========================================================================== */
/*  DLLMAIN — Entry Point                                                     */
/* ========================================================================== */

static wchar_t g_stateString[64] = L"initialized";

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved)
{
    switch (ul_reason_for_call) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hModule);
        wcscpy_s(g_stateString, _countof(g_stateString), L"loaded");
        break;

    case DLL_THREAD_ATTACH:
        break;

    case DLL_THREAD_DETACH:
        break;

    case DLL_PROCESS_DETACH:
        if (lpReserved == NULL) {
            nt_bot_stop();
            wcscpy_s(g_stateString, _countof(g_stateString), L"unloaded");
        }
        break;
    }

    (void)hModule;
    (void)lpReserved;
    return TRUE;
}
