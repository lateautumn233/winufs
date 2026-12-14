// SPDX-License-Identifier: MIT
/*
 * Read-only virtual LUN that shows the Android userdata partition to Windows as a disk with one Basic Data
 * partition, so the volume manager creates a volume and a file system (f2fs.sys) can mount it. Android's
 * GPT type for userdata is not Basic Data, so Windows makes no volume for the real partition.
 *
 * Virtual disk, 4 KiB blocks, N = userdata blocks:
 * LUN number UKE_VLUN_DEFAULT_LUN unless configured: the first number after the device's own LUNs.
 *   0          protective MBR
 *   1          GPT header
 *   2 .. 5     128 partition entries (one used: Basic Data, read-only attribute, "userdata")
 *   6 .. 255   zero
 *   256 .. 256+N-1        userdata, mapped 1:1 to the real LUN (decrypted by the metadata key there)
 *   256+N .. 256+N+3      backup entries
 *   256+N+4               backup header (last block)
 * Pure C, host-tested; the miniport emulates the SCSI commands with these helpers.
 */
#pragma once

#include <stdint.h>
#include "uke_ufs_handoff.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UKE_VLUN_DEFAULT_LUN  6u        /* StorPort probes LUNs in order and stops at the first missing one */
#define UKE_VLUN_BLOCK        4096u
#define UKE_VLUN_PART_START   256u
#define UKE_VLUN_ENTRIES      128u
#define UKE_VLUN_ENTRY_BLOCKS 4u          /* 128 entries x 128 bytes */
#define UKE_VLUN_TAIL         (UKE_VLUN_ENTRY_BLOCKS + 1u)

typedef struct _UKE_VLUN {
    uint32_t Enabled;
    uint8_t  Lun;           /* the virtual LUN number */
    uint8_t  RealLun;
    uint64_t RealStart;     /* userdata on the real LUN, 4 KiB LBAs */
    uint64_t Blocks;        /* N */
    uint64_t Total;         /* virtual disk blocks: 256 + N + 5 */
    uint8_t  DiskGuid[16];
    uint8_t  PartGuid[16];
} UKE_VLUN;

/* Derive the virtual disk from the userdata extent and its GPT unique GUID (on-disk byte order) */
int UkeVlunInit(UKE_VLUN* v, uint8_t lun, uint8_t realLun, uint64_t realStart, uint64_t blocks,
                const uint8_t partGuid[16]);

uint32_t UkeVlunCrc32(const uint8_t* p, uint32_t n);

/* Fill one synthesized (non-userdata) block */
void UkeVlunSynthBlock(const UKE_VLUN* v, uint64_t vlba, uint8_t* block);

#define UKE_VLUN_SYNTH   0   /* entirely outside userdata: fill with UkeVlunSynthBlock */
#define UKE_VLUN_MAPPED  1   /* entirely inside userdata: *realLba on the real LUN */
#define UKE_VLUN_EINVAL -1   /* beyond the disk, crossing the userdata edge, zero length */
int UkeVlunMap(const UKE_VLUN* v, uint64_t vlba, uint32_t blocks, uint64_t* realLba);

/* READ(16) CDB for the real LUN */
void UkeVlunReadCdb(uint64_t lba, uint32_t blocks, uint8_t cdb[16]);
/* WRITE(16) CDB for the real LUN, FUA kept */
void UkeVlunWriteCdb(uint64_t lba, uint32_t blocks, int fua, uint8_t cdb[16]);

/*
 * Emulated responses: write up to alloc bytes into out and return the byte count, or -1 for an unsupported
 * page / command (ILLEGAL REQUEST). INQUIRY standard data and VPD pages 0x00, 0x80, 0x83.
 */
int UkeVlunInquiry(const UKE_VLUN* v, const uint8_t* cdb, uint8_t* out, uint32_t alloc);
int UkeVlunReadCapacity10(const UKE_VLUN* v, uint8_t* out, uint32_t alloc);
int UkeVlunReadCapacity16(const UKE_VLUN* v, uint8_t* out, uint32_t alloc);
/* header only; WP unless writable (a checked list of writable ranges was handed over) */
int UkeVlunModeSense(const uint8_t* cdb, int writable, uint8_t* out, uint32_t alloc);

/*
 * REPORT LUNS from the device (data of len valid bytes in a buffer of alloc bytes): append the virtual LUN
 * when it fits and is not listed. Returns the new valid length (len when unchanged), -1 when the virtual LUN
 * number is already used by the device.
 */
int UkeVlunPatchReportLuns(uint8_t lun, uint8_t* data, uint32_t len, uint32_t alloc);

/*
 * fscrypt contents (FBE) through the virtual LUN, for the f2fs driver. Kernel callers use SCSI pass-through to
 * the virtual disk; an administrator can send the same commands, which gives no more than reading the volume.
 *
 * INQUIRY EVPD page 0xC0, the loaded FBE keys:
 *   0      0x00, 0xC0, page length (BE16)
 *   4      count, 3 reserved
 *   8 + 52*i   role, key index (operand of 0xC1), 2 reserved, key identifier[16], software secret[32]
 *   The software secret is what fscrypt derives the file name keys from (HKDF), as with a hardware-wrapped
 *   key on Linux; the contents key never leaves the inline crypto engine.
 *
 * Vendor read 0xC1, 16-byte CDB, data in, 4 KiB blocks of the userdata partition decrypted with an FBE key:
 *   0 0xC1  1 key index  2..5 partition block (BE32)  6..13 DUN of the first block (BE64)  14..15 blocks (BE16)
 *   IV_INO_LBLK_64: the DUN's low 32 bits (file block) must not carry within the request.
 */
#define UKE_VLUN_VPD_KEYS     0xC0u
#define UKE_VLUN_OP_FBE_READ  0xC1u
#define UKE_VLUN_MAX_FBE      4u
#define UKE_VLUN_KEY_ENTRY    52u

typedef struct _UKE_VLUN_FBE_KEY {
    uint8_t Role;
    uint8_t KeyId[16];
    uint8_t Secret[32];
} UKE_VLUN_FBE_KEY;

int UkeVlunKeysPage(const UKE_VLUN_FBE_KEY* keys, uint32_t count, uint8_t* out, uint32_t alloc);

/*
 * Writes through the virtual LUN (handoff v2): only WRITE(10) / WRITE(16) entirely inside one writable range,
 * rewritten to WRITE(16) on the real LUN; the crypto layer checks the range again. INQUIRY EVPD page 0xC2
 * shows the list, so the VHDX driver can compare it with its own map of the file before it writes:
 *   0      0x00, 0xC2, page length (BE16)
 *   4      ranges (BE32)
 *   8      writes accepted (BE32)   12  writes refused (BE32)
 *   16     first refused virtual LBA (BE64, all ones: none)
 *   24     virtual LBA of partition block 0 (BE64, UKE_VLUN_PART_START)
 *   32 + 8*i   range i: first partition block (BE32), blocks (BE32)
 */
#define UKE_VLUN_VPD_WRITABLE 0xC2u
#define UKE_VLUN_WRITABLE_HEADER 32u

typedef struct _UKE_VLUN_WRITE_STATS {
    uint32_t Accepted;
    uint32_t Refused;
    uint64_t FirstRefused;      /* UINT64_MAX until a write is refused */
} UKE_VLUN_WRITE_STATS;

int UkeVlunWritablePage(const UKE_WRITE_LIST* list, const UKE_VLUN_WRITE_STATS* stats, uint8_t* out,
                        uint32_t alloc);

/*
 * A write command on the virtual LUN: 1 with *realLba when it may go to the real LUN (WRITE(10/16) of
 * exactly transferBytes, inside userdata and one range of list), 0 to refuse with DATA PROTECT.
 */
int UkeVlunCheckWrite(const UKE_VLUN* v, const UKE_WRITE_LIST* list, const uint8_t* cdb, uint8_t cdbLen,
                      uint32_t transferBytes, uint64_t* realLba, uint32_t* blocks);

typedef struct _UKE_VLUN_FBE_READ {
    uint8_t  KeyIndex;
    uint32_t Block;         /* partition block */
    uint64_t Dun;
    uint32_t Blocks;
} UKE_VLUN_FBE_READ;

/* 0 and the request, or -1 (not the vendor read, zero or out of range blocks within v) */
int UkeVlunParseFbeRead(const UKE_VLUN* v, const uint8_t* cdb, uint8_t cdbLen, UKE_VLUN_FBE_READ* r);

#ifdef __cplusplus
}
#endif
