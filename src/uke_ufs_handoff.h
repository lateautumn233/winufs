// SPDX-License-Identifier: MIT
/*
 * Wrapped userdata keys handed over by AuxiliaryOS (qcom_ufs.key_handoff=1), layout as AuxOS
 * include/kernel/storage/ufs-key-handoff.h. One reserved 4 KiB page, the second memory resource of the UFS
 * _CRS. The keys are 100-byte HWKM ephemeral wrapped keys, only usable through this boot's secure world.
 * The driver copies the page once and clears it. Pure C, host-tested.
 *
 * Version 2 grows the range to 64 KiB: after the first page come the writable ranges (write_offset,
 * write_count at header bytes 52 and 56), sorted, disjoint runs of userdata data units that AuxiliaryOS
 * verified as the blocks of a pinned VHDX file. Only these may be written, through the virtual LUN.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UKE_HANDOFF_MAGIC        0x484B4655u   /* "UFKH" */
#define UKE_HANDOFF_VERSION      1u
#define UKE_HANDOFF_VERSION_WRITE 2u
#define UKE_HANDOFF_PAGE         4096u
#define UKE_HANDOFF_REGION       65536u        /* version 2 */
#define UKE_HANDOFF_WRITE_MAX    ((UKE_HANDOFF_REGION - UKE_HANDOFF_PAGE) / 8u)
#define UKE_HANDOFF_ENTRIES      8u
#define UKE_HANDOFF_WRAPPED_MAX  112u
#define UKE_HANDOFF_HEADER       64u           /* offset of the entries */
#define UKE_HANDOFF_ENTRY        136u

#define UKE_HANDOFF_ROLE_METADATA  1u
#define UKE_HANDOFF_ROLE_DE_SYSTEM 2u
#define UKE_HANDOFF_ROLE_DE_USER0  3u
#define UKE_HANDOFF_ROLE_CE_USER0  4u

typedef struct _UKE_HANDOFF_KEY {
    uint32_t Role;
    uint32_t Size;
    uint8_t  KeyId[16];
    uint8_t  Wrapped[UKE_HANDOFF_WRAPPED_MAX];
} UKE_HANDOFF_KEY;

typedef struct _UKE_HANDOFF {
    uint32_t Valid;
    uint32_t Count;
    uint32_t Lun;
    uint32_t DataUnit;
    uint64_t StartLba;          /* 4 KiB LBAs */
    uint64_t BlockCount;
    uint8_t  PartitionGuid[16];
    uint32_t WriteOffset;       /* version 2: byte offset of the writable ranges in the region */
    uint32_t WriteCount;        /* 0: userdata stays read-only */
    UKE_HANDOFF_KEY Keys[UKE_HANDOFF_ENTRIES];
} UKE_HANDOFF;

/* A run of userdata data units (4 KiB, from the partition start) the next OS may write */
typedef struct _UKE_WRITE_RANGE {
    uint32_t Start;
    uint32_t Count;
} UKE_WRITE_RANGE;

typedef struct _UKE_WRITE_LIST {
    uint32_t Count;             /* 0: nothing writable */
    UKE_WRITE_RANGE Ranges[UKE_HANDOFF_WRITE_MAX];
} UKE_WRITE_LIST;

#define UKE_HANDOFF_OK        0
#define UKE_HANDOFF_EMPTY    -1   /* no magic: nothing handed over (or already consumed) */
#define UKE_HANDOFF_EINVAL   -2   /* malformed: version, sizes, extent, roles */

/* Parse a page into out (cleared first). Never trusts a size or count from the page. */
int UkeHandoffParse(const uint8_t* page, uint32_t length, UKE_HANDOFF* out);
/* The key of role, or NULL */
const UKE_HANDOFF_KEY* UkeHandoffFind(const UKE_HANDOFF* h, uint32_t role);
/*
 * Validate ranges copied from the region for a partition of blocks data units: sorted, disjoint, non-empty,
 * inside. 0, or UKE_HANDOFF_EINVAL. The caller sets Count only after this succeeds.
 */
int UkeWriteListCheck(const UKE_WRITE_RANGE* ranges, uint32_t count, uint64_t blocks);
/* 1 when [block, block + blocks) lies inside one range of a checked list, else 0 (also for blocks == 0) */
int UkeWriteListContains(const UKE_WRITE_LIST* list, uint64_t block, uint32_t blocks);
/* Volatile clear of a buffer holding key material */
void UkeHandoffWipe(void* p, uint32_t length);

#ifdef __cplusplus
}
#endif
