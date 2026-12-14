// SPDX-License-Identifier: MIT
/*
 * UFSHCI inline crypto for the read-only P2 path: capability parsing, the crypto fields of the UTRD and
 * a table of bound keyslots that every encrypted read is checked against. Pure C, host-tested.
 *
 * Two key purposes, as Android lays userdata out:
 *   METADATA  dm-default-key (aes-256-xts, 4096-byte sectors): every block of the userdata partition that
 *             is not fscrypt file contents. DUN = LBA - partition start (4 KiB LBAs, one data unit each).
 *             Applied transparently to ordinary reads inside the partition.
 *   FBE       fscrypt contents with IV_INO_LBLK_64 (DUN = ino << 32 | file block), only through the private
 *             read interface; the caller (winf2fs) supplies the DUN.
 * Nothing here ever allows a write: an encrypted request must be a read.
 */
#pragma once

#include "uke_ufs_hw.h"
#include "uke_ufs_handoff.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UFS_REG_CCAP            0x100u      /* crypto capabilities: [7:0] CC, [15:8] CFGC - 1, [31:24] CFGPTR */
#define UFS_REG_CRYPTOCAP       0x104u      /* CC entries: [7:0] algorithm, [15:8] data unit sizes, [23:16] key size */
#define UFS_CAP_CRYPTO_SUPPORT  (1u << 28)
#define UFS_HCE_CRYPTO_ENABLE   (1u << 1)   /* CGE, set together with HCE */
#define UFS_UTRD_DW0_CE         (1u << 23)  /* crypto enable; Dw0[7:0] = CCI, Dw1 = DUN[31:0], Dw3 = DUN[63:32] */
#define UFS_CRYPTO_ALG_AES_XTS  0u
#define UFS_CRYPTO_KEY_256      3u
#define UFS_CRYPTO_DU_4096      (1u << 3)   /* data unit size bit n = 512 << n */

#define UKE_UFS_CRYPTO_MAX_KEYS 8u

typedef struct _UKE_UFS_CRYPTO_CAP {
    uint32_t NumSlots;     /* keyslots (CFGC + 1) */
    uint32_t CapIndex;     /* CRYPTOCAP entry of AES-256-XTS with 4096-byte data units */
} UKE_UFS_CRYPTO_CAP;

/*
 * From CAP, CCAP and the CC CRYPTOCAP entries (entries[i] = register 0x104 + 4 * i). Returns 1 when AES-256-XTS
 * with 4096-byte data units is available, 0 otherwise (no crypto, no such capability, malformed counts).
 */
int UkeUfsParseCryptoCap(uint32_t cap, uint32_t ccap, const uint32_t* entries, uint32_t entryCount,
                         UKE_UFS_CRYPTO_CAP* out);

/* Set the crypto fields of an already encoded UTRD: CE, CCI and the 64-bit DUN */
void UkeUfsEncodeUtrdCrypto(UKE_UFSHCI_UTRD* utrd, uint8_t cci, uint64_t dun);

typedef enum _UKE_UFS_KEY_PURPOSE {
    UKE_UFS_KEY_METADATA = 1,
    UKE_UFS_KEY_FBE = 2,
} UKE_UFS_KEY_PURPOSE;

typedef struct _UKE_UFS_KEYSLOT {
    uint8_t  Used;
    uint8_t  Purpose;
    uint8_t  Slot;          /* ICE keyslot = CCI */
    uint8_t  Programmed;    /* key loaded since the last controller reset */
    uint8_t  Lun;
    uint64_t StartLba;      /* userdata partition, 4 KiB LBAs */
    uint64_t BlockCount;
    uint8_t  KeyId[16];     /* FBE: fscrypt master key identifier; METADATA: zero */
} UKE_UFS_KEYSLOT;

typedef struct _UKE_UFS_CRYPTO_TABLE {
    uint32_t Generation;    /* part of every handle; bumped by UkeUfsCryptoRevokeAll */
    uint32_t NumSlots;
    UKE_UFS_KEYSLOT Keys[UKE_UFS_CRYPTO_MAX_KEYS];
    /* the checked writable ranges of the metadata partition (handoff v2), NULL: no write ever; kept across
       UkeUfsCryptoRevokeAll like NumSlots */
    const UKE_WRITE_LIST* Writable;
} UKE_UFS_CRYPTO_TABLE;

/* Results of the checks below */
#define UKE_UFS_CRYPTO_OK        0
#define UKE_UFS_CRYPTO_EINVAL   -1   /* malformed request, overflow, wrong DUN, write */
#define UKE_UFS_CRYPTO_ESTALE   -2   /* unknown or revoked handle */
#define UKE_UFS_CRYPTO_ENOTREADY -3  /* key not (re)programmed since reset */
#define UKE_UFS_CRYPTO_ERANGE   -4   /* outside the bound LUN / partition */
#define UKE_UFS_CRYPTO_EBUSY    -5   /* slot or purpose already bound */

void UkeUfsCryptoInit(UKE_UFS_CRYPTO_TABLE* table, uint32_t numSlots);

/*
 * Bind a key to a slot and a partition. One METADATA binding at most; FBE bindings by distinct key id.
 * keyId is required for FBE and must be 0 for METADATA. *handle receives the request handle.
 */
int UkeUfsCryptoBind(UKE_UFS_CRYPTO_TABLE* table, UKE_UFS_KEY_PURPOSE purpose, uint8_t slot, uint8_t lun,
                     uint64_t startLba, uint64_t blockCount, const uint8_t keyId[16], uint32_t* handle);

/* The slot of a handle (for programming); UKE_UFS_CRYPTO_ESTALE if unknown */
int UkeUfsCryptoSlot(const UKE_UFS_CRYPTO_TABLE* table, uint32_t handle, uint8_t* slot);
int UkeUfsCryptoMarkProgrammed(UKE_UFS_CRYPTO_TABLE* table, uint32_t handle);
/* Controller reset or keyslot clear: every key must be programmed again before use */
void UkeUfsCryptoReset(UKE_UFS_CRYPTO_TABLE* table);
/* Drop every binding; all outstanding handles become stale */
void UkeUfsCryptoRevokeAll(UKE_UFS_CRYPTO_TABLE* table);
/* Find the FBE handle bound to keyId */
int UkeUfsCryptoFindFbe(const UKE_UFS_CRYPTO_TABLE* table, const uint8_t keyId[16], uint32_t* handle);

/*
 * Private FBE read: handle must be an FBE binding, the range inside its partition, a read, and the DUNs of
 * blocks .. blocks - 1 must not carry out of the 32-bit file block part (IV_INO_LBLK_64).
 */
int UkeUfsCryptoCheckFbeRead(const UKE_UFS_CRYPTO_TABLE* table, uint32_t handle, uint8_t lun, uint64_t lba,
                             uint32_t blocks, uint64_t dun, int isWrite, uint8_t* cci);

/*
 * Ordinary request: 1 with the metadata slot and DUN when [lba, lba + blocks) lies inside the bound metadata
 * partition, 0 when it does not touch it (plain request), or an error: a request straddling the partition
 * edge, a write into it outside table->Writable, or the key not programmed.
 */
int UkeUfsCryptoMetadataFor(const UKE_UFS_CRYPTO_TABLE* table, uint8_t lun, uint64_t lba, uint32_t blocks,
                            int isWrite, uint8_t* cci, uint64_t* dun);

/*
 * LBA range of READ/WRITE(6/10/12/16): returns 1 (read), 2 (write), 0 for any other command.
 * A zero transfer length in READ/WRITE(6) means 256 blocks.
 */
int UkeUfsCdbRwRange(const uint8_t* cdb, uint8_t cdbLen, uint64_t* lba, uint32_t* blocks);

/*
 * Crypto setting of an ordinary SCSI request (4 KiB logical blocks): 1 = encrypt with *cci / *dun,
 * 0 = plain, < 0 = refuse (see UkeUfsCryptoMetadataFor; also a transfer length that does not match the CDB).
 */
int UkeUfsCryptoForCdb(const UKE_UFS_CRYPTO_TABLE* table, uint8_t lun, const uint8_t* cdb, uint8_t cdbLen,
                       uint32_t transferBytes, uint8_t* cci, uint64_t* dun);

#ifdef __cplusplus
}
#endif
