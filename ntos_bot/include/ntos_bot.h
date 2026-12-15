/*
 * ntos_bot.h — NTOS Game Helper (Güncellenmiş)
 *
 * Değişiklikler:
 *   - hotkeys -> skillHotkeys (common.h ile uyumlu)
 *   - aggroRange -> minAggroRange (common.h ile uyumlu)
 *   - hpPotPercent/mpPotPercent -> potHPPercent/potMPPercent (common.h uyumlu)
 *   - autoSkill -> autoAttack (inline olarak kullanılır)
 *   - autoBuff eklendi (party buff paylaşımı)
 *   - autoRepairs, dualWield, antiBanMode eklendi
 *   - WU-5: Behavioral Humanization API eklendi
 *
 * C — Win32 API
 * Compiled: ntosext.dll, Release x86
 */

#ifndef NTOS_BOT_H
#define NTOS_BOT_H

#ifdef __cplusplus
extern "C" {
#endif

/* Bot configuration — common.h yapılandırma uyumlu */
typedef struct {
    wchar_t    configPath[MAX_PATH];   /* yapılandırma dosyası yolu */
    unsigned int gamePid;              /* Game client process ID */
    unsigned int gameModuleBase;       /* Game module (x3.xem) base address */
    unsigned int gameModule2Base;      /* Secondary module (xcorona.xem) base address */

    /* General flags */
    unsigned char active;              /* 1 = bot aktif */
    unsigned char stealth;             /* 1 = stealth mode */
    unsigned char enabled;
    unsigned char antiBanMode;         /* extra safe mode */

    /* Combat */
    unsigned char autoAttack;          /* 1 = otomatik saldırı */
    unsigned char dualWield;           /* 1 = çift kılıç */
    unsigned char autoMount;           /* 1 = mount kullan */

    float        minAggroRange;        /* saldırı için minimum mesafe */
    unsigned short maxTargetLevelDiff;  /* max level farkı */

    /* Loot */
    unsigned char autoLoot;            /* 1 = otomatik toplama */
    unsigned char lootRange;           /* toplama mesafesi */
    unsigned char warpToTown;          /* 1 = ölünce şehre geri dön */
    wchar_t      warpCity[MAX_PATH];   /* geri döneceği şehir */

    /* Pot */
    unsigned char autoPot;             /* 1 = otomatik pot */
    float        potHPPercent;         /* HP alt threshold */
    float        potMPPercent;         /* MP alt threshold */

    /* Party / Pet / Buff */
    unsigned char autoParty;           /* 1 = party bot */
    unsigned char autoBuff;            /* 1 = party buff paylaş */
    unsigned char autoPet;             /* 1 = pet kullan */

    /* Other */
    unsigned char autoRepairs;         /* 1 = otomatik tamir */

    /* Movement */
    unsigned char randomMovement;
    float        moveWanderAngle;
    float        moveWanderInterval;

    /* Hotkeys (F1-F12) — skill ID'leri */
    unsigned short skillHotkeys[MAX_SKILL_ID];
    unsigned char  skillInUse[MAX_SKILL_ID];

    /* Timings */
    unsigned int   scanInterval;       // ms — bellek tarama aralığı
    unsigned int   actionDelay;        // ms — yapay zeka gecikmesi
    unsigned int   spamProtection;     // ms — spam koruma

    /* WU-5: Behavioral Humanization settings */
    unsigned int   idleChancePercent;    // 5–30: idle pattern frequency (%)
    unsigned int   minutesBeforeBreak;   // 15–90: break interval (minutes)
    unsigned int   breakDurationMin;     // 1–5: break minimum (minutes)
    unsigned int   breakDurationMax;     // 3–12: break maximum (minutes)
    float          missRate;             // 0.001–0.01: base miss chance
    float          wrongSkillRate;       // 0.001–0.005: wrong skill chance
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

/* Inline hooks — hide bot from game client */
int  nt_bot_apply_hooks(void);
void nt_bot_remove_hooks(void);

/* WU-5: Behavioral Humanization API */

/* Set idle pattern frequency (5–30 percent, default 15) */
void nt_bot_set_idle_chance(unsigned int percent);

/* Set break interval in minutes (15–90, default 45) */
void nt_bot_set_break_interval(unsigned int minutes);

/* Set break duration in minutes (1–12 min range, default 3–8) */
void nt_bot_set_break_duration(unsigned int minMin, unsigned int maxMin);

/* Set miss rate (0.001–0.01, default 0.005 = 0.5%) */
void nt_bot_set_miss_rate(float rate);

/* Set wrong skill rate (0.001–0.005, default 0.002 = 0.2%) */
void nt_bot_set_wrong_skill_rate(float rate);

/* Force new fatigue cycle (called when bot leaves combat) */
void nt_bot_reset_fatigue(void);

/* Get current fatigue reduction (0.0–0.15) */
float nt_bot_get_fatigue_reduction(void);

/* Get current break state (1 = in break) */
int nt_bot_is_in_break(void);

/* WU-5: Apply human-like mouse jitter to target position */
void nt_bot_apply_mouse_jitter(float* outX, float* outY);

#ifdef __cplusplus
}
#endif

#endif /* NTOS_BOT_H */
