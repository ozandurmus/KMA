/*
 * ntos_bot.c — NTOS Bot Engine
 *
 * Core functionality:
 *   - Memory scanning (player, monster, pet, inventory, party)
 *   - Attack, skill, loot, potion, pet, party management
 *   - Hotkey bindings (F1–F12), movement, positioning
 *
 * C — Win32 API + Inline x86 Assembly
 * Compiled: ntosext.dll, Release x86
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
/*  PACKET CONSTRUCTION                                                     */
/* ========================================================================== */

static int nt_bot_send_packet(unsigned char action, unsigned short param1, unsigned short param2)
{
    if (!g_botConfig.gamePid)
        return 0;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_VM_WRITE |
        PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION,
        FALSE, g_botConfig.gamePid);
    if (!hProcess)
        return 0;

    /* Build packet: [1 header] [1 action] [2 param1] [2 param2] = 6 bytes */
    BYTE packet[64] = {0};
    packet[0] = action;
    packet[1] = (BYTE)(param1 & 0xFF);
    packet[2] = (BYTE)((param1 >> 8) & 0xFF);
    packet[3] = (BYTE)(param2 & 0xFF);
    packet[4] = (BYTE)((param2 >> 8) & 0xFF);

    SIZE_T written;
    WriteProcessMemory(hProcess, (LPVOID)(g_botConfig.gameModule2Base + 0x1000),
                       packet, 6, &written);

    CloseHandle(hProcess);
    return 1;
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
            Sleep(g_botConfig.actionDelay);  /* human-like delay */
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
            Sleep(g_botConfig.actionDelay);  /* human-like delay */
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

    /* Basic attack reaction delay */
    Sleep(g_botConfig.actionDelay + 200);

    /* Move toward mob */
    nt_bot_send_packet(ACTION_MOVE, 0, 0);
    Sleep(50);  /* movement delay */

    /* Attack mob */
    nt_bot_send_packet(ACTION_ATTACK, g_monsters.ids[mobIdx], 0);

    /* Cast skill if configured */
    if (g_botConfig.autoAttack) {
        unsigned short mainSkill = g_botConfig.skillHotkeys[0]; /* F1 = main skill */
        if (mainSkill > 0) {
            nt_bot_send_packet(ACTION_SKILL, mainSkill, 0);
            Sleep(g_botConfig.actionDelay + 200);  /* human-like delay */
        }
    }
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
    Sleep(g_botConfig.actionDelay + 500);  /* human-like delay */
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
            Sleep(g_botConfig.actionDelay);  /* human-like delay */
        }
    }
}

static void nt_bot_call_pet(void)
{
    if (!g_botConfig.autoPet || !g_gameState.petOnline) return;

    nt_bot_send_packet(ACTION_PET_COMMAND, 1, 0); /* 1 = call */
    Sleep(g_botConfig.actionDelay + 1000);  /* human-like delay */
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
    Sleep(g_botConfig.actionDelay);  /* human-like delay */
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

        /* scan interval */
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

    srand((unsigned int)(GetTickCount() ^ g_botConfig.gamePid));

    memset(g_hotkeysDown, 0, sizeof(g_hotkeysDown));
    memset(g_lastHotkeyTime, 0, sizeof(g_lastHotkeyTime));

    return 1;
}

void nt_bot_run(void)
{
    if (g_botThread) return;

    g_botThread = CreateThread(NULL, 0, nt_bot_run_thread, NULL, 0, NULL);
    g_hotkeyThread = CreateThread(NULL, 0, nt_bot_hotkey_thread, NULL, 0, NULL);
    g_scanThread = CreateThread(NULL, 0, nt_bot_scan_thread, NULL, 0, NULL);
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

/* ========================================================================== */
/*  DLLMAIN — Entry Point                                                     */
/* ========================================================================== */

static wchar_t g_stateString[64] = L"initialized";

/* ========================================================================== */
/*  INLINE HOOK APPLY — ProcessCheck gizleme, module spoofing                 */
/* ========================================================================== */

static void nt_bot_apply_hooks(void)
{
    if (!g_botConfig.gamePid || !g_botConfig.gameModuleBase) return;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION,
        FALSE, g_botConfig.gamePid);
    if (!hProcess) return;

    /* Hook: Patch detection routine in game module */
    static const char pattern1[] = { 0xE8, 0x00, 0x00, 0x00, 0x00 };
    for (unsigned int i = 0; i < 0x100000; i++) {
        BYTE checkBuf[5];
        if (ReadProcessMemory(hProcess,
            (LPCVOID)(g_botConfig.gameModuleBase + i), checkBuf, 5, NULL)) {
            if (memcmp(checkBuf, pattern1, 5) == 0) {
                BYTE nops[5] = {0x90, 0x90, 0x90, 0x90, 0x90};
                WriteProcessMemory(hProcess,
                    (LPVOID)(g_botConfig.gameModuleBase + i), nops, 5, NULL);
                break;
            }
        }
    }

    CloseHandle(hProcess);
}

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
