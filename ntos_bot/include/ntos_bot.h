/*
 * ntos_bot.h — NTOS Game Helper Bot Engine
 *
 * Features:
 *   - Auto-attack, auto-loot, auto-pot, auto-pet
 *   - Party management (buff sharing)
 *   - Hotkey bindings (F1–F12)
 *   - Movement and positioning
 *
 * C — Win32 API
 * Compiled: ntosext.dll, Release x86
 */

#ifndef NTOS_BOT_H
#define NTOS_BOT_H

#ifdef __cplusplus
extern "C" {
#endif

/* Bot configuration */
typedef struct {
    wchar_t    configPath[MAX_PATH];   /* configuration file path */
    unsigned int gamePid;              /* Game client process ID */
    unsigned int gameModuleBase;       /* Game module (x3.xem) base address */
    unsigned int gameModule2Base;      /* Secondary module (xcorona.xem) base address */

    /* General flags */
    unsigned char active;              /* 1 = bot enabled */
    unsigned char enabled;

    /* Combat */
    unsigned char autoAttack;          /* 1 = auto-attack */
    unsigned char autoMount;           /* 1 = use mount */

    float        minAggroRange;        /* minimum attack distance */
    unsigned short maxTargetLevelDiff;  /* max target level difference */

    /* Loot */
    unsigned char autoLoot;            /* 1 = auto-pickup */
    unsigned char lootRange;           /* pickup distance */
    unsigned char warpToTown;          /* 1 = return to town on death */
    wchar_t      warpCity[MAX_PATH];   /* city to return to */

    /* Potions */
    unsigned char autoPot;             /* 1 = auto-potion */
    float        potHPPercent;         /* HP threshold */
    float        potMPPercent;         /* MP threshold */

    /* Party / Pet */
    unsigned char autoParty;           /* 1 = party bot */
    unsigned char autoBuff;            /* 1 = share party buffs */
    unsigned char autoPet;             /* 1 = use pet */

    /* Other */
    unsigned char autoRepairs;         /* 1 = auto-repair */

    /* Hotkeys (F1-F12) — skill IDs */
    unsigned short skillHotkeys[MAX_SKILL_ID];
    unsigned char  skillInUse[MAX_SKILL_ID];

    /* Timings */
    unsigned int   scanInterval;       /* ms — memory scan interval */
    unsigned int   actionDelay;        /* ms — action delay */
    unsigned int   spamProtection;     /* ms — spam protection */
} NT_BOT_CONFIG;

/* Initialize bot engine — call after injection */
int nt_bot_init(NT_BOT_CONFIG* config);

/* Start the bot (runs in a separate thread) */
void nt_bot_run(void);

/* Stop the bot */
void nt_bot_stop(void);

/* Toggle bot state */
void nt_bot_toggle(int enable);

/* Get current bot state string */
const wchar_t* nt_bot_get_state(void);

/* Get/set hotkey (F1-F12 -> skill ID) */
unsigned short nt_bot_get_hotkey(unsigned int vkCode);
void           nt_bot_set_hotkey(unsigned int vkCode, unsigned short skillId);

#ifdef __cplusplus
}
#endif

#endif /* NTOS_BOT_H */
