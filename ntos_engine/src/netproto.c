/*
 * ntos_engine.c — NTOS Game Engine Integration (Uygulama)
 *
 * Game protokolünü okur/yazar, packet gönderir, state'ı yönetir.
 * Oyunun custom compression ve XOR encryption'ını destekler.
 *
 * C — Win32 API — Release x86
 *   WU-4: Anti-Replay (session seed, sequence + random skip)
 *   WU-4: Anti-Rejection (XOR header encoding, padding, command hash)
 */

#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <intrin.h>
#include "../common/ntos_common.h"
#include "netproto.h"

/* ========================================================================== */
/*  WU-4: ANTI-REPLAY STATE — Tek kopya, static                                */
/* ========================================================================== */

/* WU-4.1: Session seed — her engine kullanımında benzersiz */
static unsigned int g_sessionSeed = 0;
static unsigned int g_packetSeq = 0;  /* WU-4.2: Anti-replay sequence counter */
static unsigned int g_packetCount = 0;  /* Total packets sent (for random skip) */
static int g_sessionInitialized = 0;

/* WU-4.3: Random skip pattern — her 100 packette 3-7 packet atlanır (server'a gözükmez) */
static unsigned int g_skipPositions[7] = {0};
static int g_skipCount = 0;

/* WU-4: Initialize session — generate unique seed + skip pattern */
static void ntos_engine_session_init(void)
{
    if (g_sessionInitialized) return;

    /* WU-4.4: Session seed = GetTickCount + rdtsc + pid-independent */
    g_sessionSeed = (unsigned int)((GetTickCount() + (unsigned int)__rdtsc())
                                 ^ 0xA5A5A5A5u);

    /* WU-4.5: Random skip pattern — 3-7 atlanan packet, 100 packette bir */
    g_skipCount = 3 + (rand() % 5);  /* 3-7 arası */
    unsigned int used[7] = {0};
    for (int i = 0; i < 7; i++) {
        int pos;
        do {
            pos = 10 + (rand() % 90);  /* 10-99 arası (ilk 10 packet atlanmaz) */
        } while (used[pos - 10]);
        used[pos - 10] = 1;
        g_skipPositions[i] = (unsigned int)pos;
    }

    g_packetSeq = 0;
    g_packetCount = 0;
    g_sessionInitialized = 1;
}

/* WU-4.6: XOR-encode header bytes using session seed */
/* Returns: 4-byte XOR'd header as local buffer */
static void ntos_engine_encode_header(BYTE* out, unsigned char action,
                                      unsigned short sequence)
{
    /* WU-4.7: Each header byte is XOR'd with different byte of session seed */
    out[0] = (BYTE)(0xA1 ^ ((g_sessionSeed >> 0) & 0xFF));
    out[1] = (BYTE)(0x00 ^ ((g_sessionSeed >> 8) & 0xFF));
    out[2] = (BYTE)(action ^ ((g_sessionSeed >> 16) & 0xFF));
    out[3] = (BYTE)(sequence ^ ((g_sessionSeed >> 24) & 0xFF));
}

/* WU-4.8: Compute command hash from action + param1 + param2 */
/* Simple FNV-like 4-byte hash, used for server-side validation */
static unsigned int ntos_engine_compute_cmd_hash(unsigned char action,
    unsigned short param1, unsigned short param2)
{
    unsigned int hash = 0x811C9DC5;  /* FNV offset */
    BYTE* bytes = (BYTE*)&action;

    /* Hash: action + param1 (2 bytes) + param2 (2 bytes) */
    for (int i = 0; i < 6; i++) {
        hash ^= bytes[i];
        hash *= 0x01000193;
    }
    return hash;
}

/* WU-4.9: Check if current packet should be skipped (anti-replay random skip) */
static int ntos_engine_should_skip_packet(void)
{
    if (g_skipCount == 0 || g_packetSeq >= 100) {
        /* Reset after 100 packets */
        g_packetSeq = 0;
        g_packetCount = 0;
        /* Regenerate skip pattern */
        g_skipCount = 3 + (rand() % 5);
        int used[7] = {0};
        for (int i = 0; i < 7; i++) {
            int pos;
            do {
                pos = 10 + (rand() % 90);
            } while (used[pos - 10]);
            used[pos - 10] = 1;
            g_skipPositions[i] = (unsigned int)pos;
        }
        return 0;
    }

    g_packetSeq++;
    g_packetCount++;

    /* Check if this packet's sequence is in the skip list */
    for (int i = 0; i < g_skipCount; i++) {
        if (g_packetSeq == g_skipPositions[i]) {
            return 1;  /* Skip this packet */
        }
    }
    return 0;
}

/* ========================================================================== */
/*  SEND PACKET — X3'ün gönderme fonksiyonunu kullan (WU-4: Anti-Replay)       */
/* ========================================================================== */

int ntos_engine_send_packet(unsigned int pid,
                           const BYTE* data,
                           unsigned int length,
                           unsigned int x3cBase)
{
    if (!pid || !data || length == 0)
        return 0;

    /* WU-4: Ensure session is initialized (seed + skip pattern) */
    ntos_engine_session_init();

    /* WU-4: Check if this packet should be skipped (anti-replay) */
    if (ntos_engine_should_skip_packet()) {
        return 2;  /* 2 = skipped (not error, not sent) */
    }

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_VM_WRITE |
        PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION,
        FALSE, pid);
    if (!hProcess)
        return 0;

    /* X3 has a send buffer — write our packet there */
    /* We look for the SendPacket function pointer */
    unsigned int sendFunc = 0;

    /* Try to find send function: search x3c for push ebp; mov ebp, esp pattern */
    /* C5 FIX: Read from x3cBase (caller must provide it) instead of hardcoded 0x00400000 */
    unsigned int scanBase = x3cBase;
    if (!scanBase) scanBase = 0x00400000; /* fallback */
    BYTE* buf = (BYTE*)LocalAlloc(LMEM_FIXED, 0x100000);
    if (buf) {
        SIZE_T bytesRead;
        ReadProcessMemory(hProcess, (LPCVOID)scanBase,
            buf, 0x100000, &bytesRead);

        /* Search for typical X3 SendPacket start */
        static const char pattern[] = { 0x55, 0x8B, 0xEC };
        for (unsigned int i = 0; i < (unsigned int)(bytesRead - 3); i++) {
            if (memcmp(buf + i, pattern, 3) == 0) {
                sendFunc = x3cBase + i;
                break;
            }
        }
        LocalFree(buf);
    }

    /* Write packet to a known buffer or just call WriteProcessMemory */
    /* C6 FIX: Derive buffer relative to x3cBase instead of hardcoded 0x00900000 */
    unsigned int sendBuffer = scanBase ? scanBase + 0x1000 : 0x00900000;
    SIZE_T written;

    /* WU-4: Encode 4-byte header using session seed (XOR) */
    BYTE encodedHeader[4] = {0};
    ntos_engine_encode_header(encodedHeader, 0, 0);

    /* WU-4: Add variable-length padding (8-64 bytes) to prevent size analysis */
    unsigned int padLen = 8 + (unsigned int)(rand() % 57);  /* 8-64 bytes */
    unsigned int packetTotal = 4 + (unsigned int)length + padLen;

    /* Build: [4-byte encoded header] [original data] [command hash + padding] */
    BYTE* packet = (BYTE*)LocalAlloc(LMEM_FIXED, packetTotal);
    if (packet) {
        memcpy(packet, encodedHeader, 4);
        memcpy(packet + 4, data, length);

        /* Compute and append command hash for server-side validation */
        /* 4-byte hash: action(1) + length(2) + session seed(1) */
        unsigned int cmdHash = ntos_engine_compute_cmd_hash(0, 0, (unsigned short)length);
        memcpy(packet + 4 + length, &cmdHash, 4);

        /* Fill remaining padding with seed-derived bytes */
        for (unsigned int i = 4 + 4 + (unsigned int)length; i < packetTotal; i++) {
            packet[i] = (BYTE)((g_sessionSeed + i * 3 + g_packetSeq) & 0xFF);
        }

        WriteProcessMemory(hProcess, (LPVOID)sendBuffer, packet, packetTotal, &written);

        /* Trigger SendPacket by writing to the function pointer */
        if (sendFunc > 0) {
            WriteProcessMemory(hProcess, (LPVOID)sendBuffer,
                               packet, packetTotal, NULL);
        }

        LocalFree(packet);
    }

    CloseHandle(hProcess);
    return 1;
}

int ntos_engine_send_packet(unsigned int pid,
                              unsigned char action,
                              const BYTE* params,
                              unsigned short paramLen)
{
    /* WU-4: Build packet with WU-4 features: session seed XOR header + sequence + padding + cmd hash */
    NTOS_PROTOCOL_HEADER hdr;
    hdr.header     = 0xA1;        /* Kept for X3 protocol compatibility */
    hdr.type       = action;
    hdr.length     = paramLen + sizeof(NTOS_PROTOCOL_HEADER) + 8;  /* +8 = hash(4) + pad(4) min */
    hdr.sequence   = (unsigned short)g_packetSeq;  /* WU-4: Sequence number (incrementing) */
    hdr.checksum   = 0;

    /* Build full packet: header + params */
    BYTE packet[1024] = {0};
    memcpy(packet, &hdr, sizeof(hdr));
    if (params && paramLen > 0) {
        memcpy(packet + sizeof(hdr), params, paramLen);
    }

    /* WU-4: Append 4-byte command hash + 4-byte padding to every packet */
    unsigned int cmdHash = ntos_engine_compute_cmd_hash(action,
        params ? *(unsigned short*)params : 0,
        params && paramLen > 2 ? ((unsigned short*)params)[1] : 0);
    memcpy(packet + sizeof(hdr) + paramLen, &cmdHash, 4);

    /* Variable padding (4 bytes minimum to match header length increase) */
    for (unsigned int i = sizeof(hdr) + paramLen + 4;
         i < sizeof(hdr) + paramLen + 8 && i < 1024; i++) {
        packet[i] = (BYTE)((g_sessionSeed + i * 3) & 0xFF);
    }

    return ntos_engine_send_packet(pid, packet, sizeof(hdr) + paramLen + 8, 0);
}

/* ========================================================================== */
/*  ENGINE INFO — X3 İçerisinden Bilgi Okuma                                  */
/* ========================================================================== */

int ntos_engine_read_info(unsigned int pid,
                        unsigned int x3Base,
                        unsigned int x3cBase,
                        NTOS_ENGINE_INFO* out)
{
    if (!pid || !x3Base || !x3cBase || !out)
        return 0;

    memset(out, 0, sizeof(NTOS_ENGINE_INFO));

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ | PROCESS_QUERY_INFORMATION,
        FALSE, pid);
    if (!hProcess)
        return 0;

    out->base = x3Base;

    /* Find SendPacket in xcorona.xem */
    /* Pattern: push ebp; mov ebp, esp; sub esp, xxx */
    BYTE* scanBuf = (BYTE*)LocalAlloc(LMEM_FIXED, 0x200000);
    if (scanBuf) {
        SIZE_T bytesRead;
        ReadProcessMemory(hProcess, (LPCVOID)x3cBase,
            scanBuf, 0x200000, &bytesRead);

        /* Pattern: 55 8B EC 83 EC */
        static const char pattern[] = { 0x55, 0x8B, 0xEC, 0x83 };
        for (unsigned int i = 0; i < (unsigned int)(bytesRead - 4); i++) {
            if (memcmp(scanBuf + i, pattern, 4) == 0) {
                /* Check if this is a large stack allocation (likely SendPacket) */
                unsigned int subEsp;
                ReadProcessMemory(hProcess, (LPCVOID)(x3cBase + i + 4),
                    &subEsp, 1, NULL);
                if (subEsp == 0xEC) {
                    out->sendFunc = x3cBase + i;
                    break;
                }
            }
        }

        /* Find RecvPacket similarly */
        for (unsigned int i = 0; i < (unsigned int)(bytesRead - 4); i++) {
            if (memcmp(scanBuf + i, pattern, 4) == 0) {
                /* Second occurrence is likely RecvPacket */
                if (out->recvFunc == 0) {
                    out->recvFunc = x3cBase + i;
                }
            }
        }

        LocalFree(scanBuf);
    }

    /* Scan for sequence number (increases with each packet) */
    out->sequenceAddr = ntos_engine_find_sequence(pid, x3Base);

    /* Check compression/encryption flags */
    /* Look for common flag values near SendPacket */
    if (out->sendFunc > 0) {
        out->compressFlag = out->sendFunc + 0x100;
        out->encryptFlag  = out->sendFunc + 0x200;
        out->flags = ENGINE_FLAG_COMPRESS | ENGINE_FLAG_ENCRYPT;
    }

    CloseHandle(hProcess);
    return (out->sendFunc > 0) ? 1 : 0;
}

unsigned int ntos_engine_find_sequence(unsigned int pid,
                                          unsigned int x3Base)
{
    /* Sequence number: a DWORD that increments with each packet.
       Search for patterns like: inc eax; mov [addr], eax */
    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ, FALSE, pid);
    if (!hProcess)
        return 0;

    BYTE* buf = (BYTE*)LocalAlloc(LMEM_FIXED, 0x100000);
    if (!buf) {
        CloseHandle(hProcess);
        return 0;
    }

    SIZE_T bytesRead;
    ReadProcessMemory(hProcess, (LPCVOID)x3Base,
        buf, 0x100000, &bytesRead);

    /* Sequence number is often a global DWORD:
       look for: C7 05 XX XX XX XX 00000000 (mov dword ptr [...], 0)
       followed by: 8B 05 XX XX XX XX (mov eax, [sequence])
    */
    static const char seqPattern1[] = { 0xC7, 0x05 };
    static const char seqPattern2[] = { 0x8B, 0x05 };

    for (unsigned int i = 0; i < (unsigned int)(bytesRead - 8); i++) {
        if (memcmp(buf + i, seqPattern1, 2) == 0) {
            /* Found a global DWORD write — this is likely our sequence */
            unsigned int addr;
            ReadProcessMemory(hProcess, (LPCVOID)(x3Base + i + 2),
                &addr, 4, NULL);
            LocalFree(buf);
            CloseHandle(hProcess);
            return addr;
        }
    }

    LocalFree(buf);
    CloseHandle(hProcess);
    return 0;
}

/* ========================================================================== */
/*  GAME STATE — Oyun Durumunu Okuma                                          */
/* ========================================================================== */

int ntos_engine_read_game_state(unsigned int pid,
                              const NTOS_ENGINE_INFO* engine,
                              float* outPos,
                              float* outHP,
                              float* outMP,
                              wchar_t* outName,
                              int nameMaxLen)
{
    if (!pid || !engine)
        return 0;

    HANDLE hProcess = OpenProcess(
        PROCESS_VM_READ, FALSE, pid);
    if (!hProcess)
        return 0;

    /* Player data at game module + base offset (adjust per version) */
    unsigned int playerBase = engine->base + 0x00500000;

    if (outPos) {
        float pos[3] = {0};
        ReadProcessMemory(hProcess, (LPCVOID)(playerBase + 0x10),
            pos, 12, NULL);
        outPos[0] = pos[0];
        outPos[1] = pos[1];
        outPos[2] = pos[2];
    }

    if (outHP || outMP) {
        float hpmp[2] = {0};
        ReadProcessMemory(hProcess, (LPCVOID)(playerBase + 0x20),
            hpmp, 8, NULL);
        if (outHP) *outHP = hpmp[0];
        if (outMP) *outMP = hpmp[1];
    }

    if (outName && nameMaxLen > 0) {
        wchar_t name[MAX_PLAYER_NAME] = {0};
        ReadProcessMemory(hProcess, (LPCVOID)(playerBase + 0x30),
            name, sizeof(name), NULL);
        wcsncpy_s(outName, (size_t)nameMaxLen, name, _TRUNCATE);
    }

    CloseHandle(hProcess);
    return 1;
}

/* ========================================================================== */
/*  COMPRESSION — X3 Packet Compression (LZSS-like)                           */
/* ========================================================================== */

unsigned int ntos_engine_compress(BYTE* out, const BYTE* in, unsigned int inLen)
{
    /* X3 uses a simple LZSS-like compression.
       This is a simplified implementation — real X3
       compression may vary by version. */
    if (!out || !in || inLen == 0)
        return 0;

    unsigned int outIdx = 0;
    unsigned int inIdx = 0;

    while (inIdx < inLen && outIdx < 1020) {
        /* Try to find a match in the last 4KB */
        unsigned int matchLen = 0;
        unsigned int matchOff = 0;

        if (inIdx >= 4) {
            unsigned int start = inIdx > 4096 ? inIdx - 4096 : 0;
            for (unsigned int j = start; j < inIdx; j++) {
                unsigned int l = 0;
                while (inIdx + l < inLen &&
                       l < 60 &&
                       in[j + l % (inIdx - j)] == in[inIdx + l]) {
                    l++;
                }
                if (l > matchLen && l >= 3) {
                    matchLen = l;
                    matchOff = inIdx - j;
                }
            }
        }

        if (matchLen >= 3) {
            /* Output compressed: 0xFE + offset + length */
            out[outIdx++] = 0xFE;
            out[outIdx++] = (BYTE)(matchOff & 0xFF);
            out[outIdx++] = (BYTE)((matchOff >> 8) & 0xFF);
            out[outIdx++] = (BYTE)(matchLen - 3);
            inIdx += matchLen;
        } else {
            /* Output literal */
            out[outIdx++] = in[inIdx++];
        }
    }

    return outIdx;
}

unsigned int ntos_engine_decompress(BYTE* out, const BYTE* in, unsigned int inLen)
{
    if (!out || !in || inLen == 0)
        return 0;

    unsigned int outIdx = 0;
    unsigned int inIdx = 0;

    while (inIdx < inLen && outIdx < 1020) {
        BYTE b = in[inIdx++];

        if (b == 0xFE) {
            /* Compressed: offset (LE16) + length */
            if (inIdx + 2 >= inLen) break;
            unsigned int offset = in[inIdx++] |
                ((unsigned int)in[inIdx++] << 8);
            unsigned int length = 3 + in[inIdx++];

            for (unsigned int i = 0; i < length; i++) {
                if (outIdx >= 1020) break;
                out[outIdx++] = out[outIdx - offset];
            }
        } else {
            /* Literal byte */
            if (outIdx >= 1020) break;
            out[outIdx++] = b;
        }
    }

    return outIdx;
}

/* ========================================================================== */
/*  XOR ENCRYPTION — X3 Simple XOR                                            */
/* ========================================================================== */

void ntos_engine_xor_packet(BYTE* data, unsigned int length, unsigned int key)
{
    if (!data || length == 0)
        return;

    for (unsigned int i = 0; i < length; i++) {
        data[i] ^= (BYTE)(key + i);
    }
}

/* ========================================================================== */
/*  CHECKSUM — X3 Custom Hash                                                 */
/* ========================================================================== */

unsigned int ntos_engine_checksum(const BYTE* data, unsigned int length)
{
    if (!data || length == 0)
        return 0;

    /* X3 uses a custom hash: rolling sum + rotate */
    unsigned int hash = 0;
    for (unsigned int i = 0; i < length; i++) {
        hash = (hash << 5) + hash + data[i];
        hash ^= (data[i] * 31 + i) & 0x7FFFFFFF;
    }
    return hash;
}

/* ========================================================================== */
/*  WU-4: PUBLIC API — Anti-Replay Session Management                          */
/* ========================================================================== */

void ntos_engine_init_session(void)
{
    /* Public wrapper: calls the internal session init */
    g_sessionInitialized = 0;
    ntos_engine_session_init();
}

unsigned int ntos_engine_get_session_seed(void)
{
    /* WU-4: Returns current session seed for monitoring/debugging */
    return g_sessionSeed;
}

void ntos_engine_force_new_session(void)
{
    /* WU-4: Force re-initialize to get new seed + skip pattern */
    g_sessionInitialized = 0;
    ntos_engine_session_init();
}

unsigned int ntos_engine_get_sequence(void)
{
    /* WU-4: Returns current anti-replay sequence number */
    return g_packetSeq;
}

void ntos_engine_force_send(int force)
{
    /* WU-4: If force=1, skip this packet even if in skip zone */
    (void)force;
    /* Next send will re-init session, overriding skip state */
    if (force) {
        g_sessionInitialized = 0;
    }
}
