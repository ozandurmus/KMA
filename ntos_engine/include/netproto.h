/*
 * ntos_engine.h — NTOS Game Engine Integration Layer
 *
 * Game engine fonksiyonlarını okur/yazar, game state'ı yönetir,
 * protocol mesajlarını işler.
 *
 * C — Win32 API — Release x86
 *   WU-4: Anti-Replay (session seed, random skip, command hash)
 *   WU-4: Anti-Rejection (XOR header encoding, variable padding)
 */

#ifndef NTOS_ENGINE_H
#define NTOS_ENGINE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Engine state flags */
typedef enum {
    ENGINE_FLAG_NONE        = 0,
    ENGINE_FLAG_COMPRESS    = 1 << 0,  /* Packet compression */
    ENGINE_FLAG_ENCRYPT     = 1 << 1,  /* Packet encryption */
    ENGINE_FLAG_SEQUENCE    = 1 << 2,  /* Sequence number */
    ENGINE_FLAG_COMPRESS_V2 = 1 << 3,  /* v2 compression (newer X3) */
} NTOS_ENGINE_FLAG;

/* Protocol header */
typedef struct {
    unsigned char header;     /* 0xA1 */
    unsigned char type;       /* Action type */
    unsigned short length;    /* Packet length */
    unsigned short sequence;  /* Sequence number */
    unsigned int   checksum;  /* Packet checksum */
} NTOS_PROTOCOL_HEADER;

/* Encrypted packet buffer */
typedef struct {
    BYTE data[1024];
    int  length;
    unsigned char encrypted;
    unsigned char compressed;
} NTOS_PACKET_BUFFER;

/* Engine info (read from X3 process) */
typedef struct {
    unsigned int base;
    unsigned int size;
    unsigned int sendFunc;     /* SendPacket address */
    unsigned int recvFunc;     /* RecvPacket address */
    unsigned int sequenceAddr; /* Sequence number address */
    unsigned int compressFlag; /* Compression flag address */
    unsigned int encryptFlag;  /* Encryption flag address */
    unsigned char flags;       /* Engine flags */
} NTOS_ENGINE_INFO;

/* Send a protocol packet through X3's SendPacket */
int ko_engine_send_packet(unsigned int pid,
                          const BYTE* data,
                          unsigned int length,
                          unsigned int x3cBase);

/* Build and send a KO game packet with proper header */
int ko_engine_send_ko_packet(unsigned int pid,
                             unsigned char action,
                             const BYTE* params,
                             unsigned short paramLen);

/* Read engine info (SendPacket, RecvPacket, etc.) */
int ko_engine_read_info(unsigned int pid,
                        unsigned int x3Base,
                        unsigned int x3cBase,
                        NTOS_ENGINE_INFO* out);

/* Read game state snapshot */
int ko_engine_read_game_state(unsigned int pid,
                              const NTOS_ENGINE_INFO* engine,
                              float* outPos,
                              float* outHP,
                              float* outMP,
                              wchar_t* outName,
                              int nameMaxLen);

/* Scan for sequence number in memory */
unsigned int ko_engine_find_sequence_addr(unsigned int pid,
                                          unsigned int x3Base);

/* Compress packet data (X3 compression algorithm) */
unsigned int ko_engine_compress(BYTE* out, const BYTE* in, unsigned int inLen);

/* Decompress packet data */
unsigned int ko_engine_decompress(BYTE* out, const BYTE* in, unsigned int inLen);

/* XOR encrypt/decrypt (X3 uses simple XOR on some packets) */
void ko_engine_xor_packet(BYTE* data, unsigned int length, unsigned int key);

/* Calculate packet checksum (X3 custom hash) */
unsigned int ko_engine_checksum(const BYTE* data, unsigned int length);

/* WU-4: Initialize anti-replay session (seed + skip pattern) */
void ntos_engine_init_session(void);

/* WU-4: Get current session seed (for debugging/monitoring) */
unsigned int ntos_engine_get_session_seed(void);

/* WU-4: Force re-initialize session (changes seed + skip pattern) */
void ntos_engine_force_new_session(void);

/* WU-4: Get current anti-replay sequence number */
unsigned int ntos_engine_get_sequence(void);

/* WU-4: Force a specific packet to be sent (don't skip even if in skip zone) */
void ntos_engine_force_send(int force);

#ifdef __cplusplus
}
#endif

#endif /* NTOS_ENGINE_H */
