/*
 * ntos_common.h — Paylaşılan türler, sabitler, fonksiyon prototipleri
 * C/C++ — Win32 API — Release x86 hedefi
 */

#ifndef NTOS_COMMON_H
#define NTOS_COMMON_H

#ifdef __cplusplus
extern "C" {
#endif

/* ========================================================================== */
/*  TANIMLAR — KO Game Memory Layout (x3.xem based)                           */
/* ========================================================================== */

#define NTOS_X3_XEM           L"x3.xem"
#define NTOS_XCORONA_XEM      L"xcorona.xem"
#define NTOS_XMAG_XEM         L"xmag.xem"
#define NTOS_XNINA_XEM        L"xnina.xem"
#define NTOS_XXD0_XEM         L"xxd-0.xem"
#define NTOS_KERNEL_DRIVER    L"xhunter1.sys"

/* Process name */
#define NTOS_PROC_NAME        L"X3S.exe"
#define NTOS_INJECTOR_NAME    L"launcher.exe"
#define NTOS_BYPASS_NAME      L"ntoskrnl-ext.dll"
#define NTOS_BOT_NAME         L"ntosext.dll"

/* Memory constants */
#define MAX_MODULES         32
#define MAX_PLAYER_NAME     20
#define MAX_SKILL_ID        300
#define MAX_MONSTER_ID      500
#define MAX_PARTY_MEMBER    5
#define MAX_PET_NAME        30

/* Key codes (VK) */
#define VK_F1               0x70
#define VK_F2               0x71
#define VK_F3               0x72
#define VK_F4               0x73
#define VK_F5               0x74
#define VK_F6               0x75
#define VK_F7               0x76
#define VK_F8               0x77
#define VK_F9               0x78
#define VK_F10              0x79
#define VK_F11              0x7A
#define VK_F12              0x7B

/* Action IDs (KO Game Protocol) */
typedef enum {
    ACTION_MOVE       = 0x01,
    ACTION_ATTACK     = 0x02,
    ACTION_SKILL      = 0x03,
    ACTION_ITEM_USE   = 0x04,
    ACTION_SPEAK      = 0x05,
    ACTION_LOOT       = 0x06,
    ACTION_EQUIP      = 0x07,
    ACTION_STATUS     = 0x08,
    ACTION_PET_COMMAND = 0x09,
    ACTION_PARTY      = 0x0A,
    ACTION_WARP       = 0x0B,
    ACTION_JUMP       = 0x0C,
    ACTION_DANCE      = 0x0D,
    ACTION_EMOTE      = 0x0E,
    ACTION_MOUNT      = 0x0F,
    ACTION_CAMP       = 0x10,
    ACTION_CHAT       = 0x11,
} NTOS_ACTION;

/* Character class */
typedef enum {
    CLASS_WARRIOR = 0,
    CLASS_MAGE    = 1,
    CLASS_NINJA   = 2,
    CLASS_XINA    = 3,
    CLASS_MORPH   = 4,
} NTOS_CLASS;

/* Skill structure */
typedef struct {
    unsigned short id;
    const wchar_t* name;
    unsigned int   mpCost;
    unsigned short castTime;  // ms
    unsigned short cooldown;   // ms
    unsigned char  priority;   // 1-9 (9 = highest)
    unsigned char  range;      // game units
} NTOS_SKILL;

/* Player info (read from memory) */
typedef struct {
    unsigned int   pid;
    unsigned int   handle;
    unsigned char  class_;
    unsigned short level;
    wchar_t        name[MAX_PLAYER_NAME];
    float          pos[3];    // x, y, z
    float          hpPercent;
    float          mpPercent;
    unsigned char  inCombat;
    unsigned char  isPartyLeader;
    unsigned int   targetId;
    wchar_t        targetName[MAX_PLAYER_NAME];
} NTOS_PLAYER;

/* Monster info (from game memory) */
typedef struct {
    unsigned int   id;
    wchar_t        name[MAX_PLAYER_NAME];
    float          pos[3];
    float          distance;
    short          hpPercent;
    short          aggroRange;
    unsigned short attackRange;
    short          dead;
} NTOS_MONSTER;

/* Party member */
typedef struct {
    wchar_t    name[MAX_PLAYER_NAME];
    float      pos[3];
    short      hpPercent;
    unsigned char online;
    unsigned char inParty;
} NTOS_PARTY_MEMBER;

/* Pet info */
typedef struct {
    wchar_t    name[MAX_PET_NAME];
    float      pos[3];
    short      hpPercent;
    unsigned char online;
    unsigned char following;
    unsigned char inCombat;
} NTOS_PET;

/* Inventory item */
typedef struct {
    unsigned short id;
    unsigned short count;
    unsigned short slot;
    unsigned char  type;  // 0=normal, 1=potion, 2=scroll, 3=equip, 4=quest
    unsigned char  usable;
} NTOS_ITEM;

/* Bot state */
typedef enum {
    BOT_STATE_IDLE      = 0,
    BOT_STATE_HUNTING   = 1,
    BOT_STATE_LOOTING   = 2,
    BOT_STATE_REFUELING = 3,
    BOT_STATE_REPOSITIONING = 4,  // warp to town
    BOT_STATE_ASSOCIATED = 5,
    BOT_STATE_AWAY      = 6,
    BOT_STATE_MOUNTED   = 7,
    BOT_STATE_SEATED    = 8,
    BOT_STATE_PERFORMING = 9,
} NTOS_BOT_STATE;

/* Configuration */
typedef struct {
    wchar_t        koRoot[MAX_PATH];
    unsigned char  enabled;
    unsigned char  autoAttack;
    unsigned char  autoLoot;
    unsigned char  autoPot;
    unsigned char  autoParty;
    unsigned char  autoMount;
    unsigned char  autoPet;
    unsigned char  autoBuff;
    unsigned char  autoRepairs;
    unsigned char  dualWield;
    unsigned char  stealth;
    unsigned char  antiBanMode;  // extra safe

    float          potHPPercent;
    float          potMPPercent;
    float          minAggroRange;
    unsigned short maxTargetLevelDiff;
    unsigned char  lootRange;
    unsigned char  warpToTown;
    wchar_t        warpCity[MAX_PATH];

    /* Skill bindings (F1-F12) */
    unsigned short skillHotkeys[MAX_SKILL_ID];
    unsigned char  skillInUse[MAX_SKILL_ID];

    unsigned int   scanInterval;    // ms
    unsigned int   actionDelay;     // ms (human-like delay)
    unsigned int   spamProtection;  // ms

    /* Anti-detection */
    unsigned char  randomMovement;
    float          moveWanderAngle;
    float          moveWanderInterval;
    unsigned char  keyStrokeRandomize;
    int            keyStrokeRandomizeMs;
} NTOS_CONFIG;

/* ========================================================================== */
/*  INJECTOR / LAUNCHER API                                                  */
/* ========================================================================== */

/* Find game process by name. Returns process ID, 0 if not found. */
unsigned int nt_find_process(const wchar_t* procName);

/* Get base address of a module in a process. Returns 0 if not found. */
unsigned int nt_find_module(unsigned int pid, const wchar_t* moduleName);

/* Read memory from game process. Returns bytes read. */
unsigned int nt_read_memory(unsigned int pid, unsigned int address, void* buffer, unsigned int size);

/* Write bytes to game process memory. Returns 1 on success. */
int nt_write_memory(unsigned int pid, unsigned int address, const void* data, unsigned int size);

/* Inject DLL via CreateRemoteThread + LoadLibraryW. Returns 1 on success. */
int nt_inject_dll(unsigned int pid, const wchar_t* dllPath);

/* Get PE base + size from injected DLL (for patching). */
typedef struct {
    unsigned int base;
    unsigned int size;
} NTOS_PE_INFO;

int nt_get_pe_info(unsigned int pid, const wchar_t* dllName, NTOS_PE_INFO* out);

#ifdef __cplusplus
}
#endif

#endif /* NTOS_COMMON_H */
