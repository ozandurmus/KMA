/*
 * ntos_bypass.h — Anti-Cheat Bypass Internal DLL
 *
 * Features:
 *   - Inline hook process check functions
 *   - NOP out enumeration scanners
 *   - Hide component DLLs from module enumeration
 *   - Patch kernel driver checks
 *   - SendPacket signature masking
 *   - WU-3: Self-integrity checksums (all 3 DLLs), 60s periodic check
 *   - WU-3: Self-heal on integrity mismatch (re-apply all 7 layers)
 *   - WU-2: Thread hiding (random stack, priority, game module names)
 *
 * C — Win32 API + Inline x86 Assembly
 * Compiled as: ntoskrnl-ext.dll, Release x86
 */

#ifndef NTOS_BYPASS_H
#define NTOS_BYPASS_H

#ifdef __cplusplus
extern "C" {
#endif

/* Bypass configuration (set from injector or config file) */
typedef struct {
    unsigned int gameBase;           /* x3.xem base address */
    unsigned int x3cBase;          /* xcorona.xem base address */
    unsigned int targetPid;        /* Target process ID */
    unsigned char active;          /* 1 = bypass active */
    unsigned char stealthMode;     /* 1 = full stealth (hide everything) */
    unsigned char scanProtection;  /* 1 = protect memory scans */
    unsigned char packetMask;      /* 1 = mask send packet signatures */
    int verbose;                   /* Debug logging */
} NTOS_BYPASS_CONFIG;

/* Initialize bypass — call from DllMain or externally */
int ntos_bypass_init(NTOS_BYPASS_CONFIG* config);

/* Cleanup — called on DLL unload */
void ntos_bypass_cleanup(void);

/* Toggle bypass state */
void ntos_bypass_toggle(int enable);

/* Get current bypass status */
int ntos_bypass_is_active(void);

/* WU-3: Force integrity verification of all 3 components (returns 1 if OK) */
int ntos_verify_integrity(void);

#ifdef __cplusplus
}
#endif

#endif /* NTOS_BYPASS_H */
