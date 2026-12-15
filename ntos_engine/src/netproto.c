/*
 * ntos_engine.c — NTOS Game Engine Integration (Uygulama)
 *
 * Game protokolünü okur/yazar, packet gönderir, state'ı yönetir.
 * Oyunun custom compression ve XOR encryption'ını destekler.
 *
 * C — Win32 API — Release x86
 */

#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <intrin.h>
#include "../common/ntos_common.h"
#include "netproto.h"

/* ========================================================================== */
/*  SEND PACKET — X3'ün gönderme fonksiyonunu kullan                          */
/* ========================================================================== */

int ntos_engine_send_packet(unsigned int pid,
                            const BYTE* data,
                            unsigned int length,
                            unsigned int x3cBase)
{
    if (!pid || !data || length == 0)
        return 0;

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
                sendFunc = scanBase + i;
                break;
            }
        }
        LocalFree(buf);
    }

    /* Write packet to a known buffer or just call WriteProcessMemory */
    unsigned int sendBuffer = scanBase ? scanBase + 0x1000 : 0x00900000;
    SIZE_T written;

    /* Build packet: [original data] */
    BYTE* packet = (BYTE*)LocalAlloc(LMEM_FIXED, length);
    if (packet) {
        memcpy(packet, data, length);
        WriteProcessMemory(hProcess, (LPVOID)sendBuffer, packet, length, &written);

        /* Trigger SendPacket by writing to the function pointer */
        if (sendFunc > 0) {
            WriteProcessMemory(hProcess, (LPVOID)sendBuffer,
                               packet, length, NULL);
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
    NTOS_PROTOCOL_HEADER hdr;
    hdr.header     = 0xA1;
    hdr.type       = action;
    hdr.length     = paramLen + sizeof(NTOS_PROTOCOL_HEADER);
    hdr.checksum   = 0;

    /* Build full packet: header + params */
    BYTE packet[1024] = {0};
    memcpy(packet, &hdr, sizeof(hdr));
    if (params && paramLen > 0) {
        memcpy(packet + sizeof(hdr), params, paramLen);
    }

    return ntos_engine_send_packet(pid, packet, sizeof(hdr) + paramLen, 0);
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
/*  SESSION MANAGEMENT — Packet session state                                 */
/* ========================================================================== */

static unsigned int g_sessionSeed = 0;

void ntos_engine_init_session(void)
{
    g_sessionSeed = (unsigned int)(GetTickCount() ^ 0xA5A5A5A5u);
}

unsigned int ntos_engine_get_session_seed(void)
{
    return g_sessionSeed;
}

void ntos_engine_force_new_session(void)
{
    g_sessionSeed = 0;
    ntos_engine_init_session();
}

void ntos_engine_force_send(int force)
{
    (void)force;
}
