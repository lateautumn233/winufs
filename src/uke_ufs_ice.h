// SPDX-License-Identifier: MIT
/*
 * Qualcomm Inline Crypto Engine with HWKM v2 (hardware-wrapped keys only), as in the AuxOS qcom-ice driver.
 * On SM8750 the ICE registers sit at UFS base + 0x4000 (DT reg "ice" 0x1d88000, size 0x18000), inside the
 * MMIO span the ACPI UFS device already describes. Register access and delays come from UKE_ICE_IO, so the
 * sequences are host-tested against a register model.
 *
 * Order around a UFS host controller enable (as AuxOS qcom_ufs_hce_start): HCE = 0, UkeIceEnable, HCE =
 * enable | CGE, then program every bound key again (a controller enable drops the keyslots).
 */
#pragma once

#include "uke_ufs_scm.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UKE_ICE_OFFSET_IN_UFS        0x4000u
#define UKE_ICE_REG_CONTROL          0x0000u
#define UKE_ICE_LEGACY_MODE          (1u << 0)
#define UKE_ICE_REG_VERSION          0x0008u
#define UKE_ICE_REG_FUSE_SETTING     0x0010u
#define UKE_ICE_FUSE_BLOCKS_KEYS     0x7u            /* fuse setting, force HW key 0, force HW key 1 */
#define UKE_ICE_REG_BIST_STATUS      0x0070u
#define UKE_ICE_BIST_BUSY            (0xFu << 28)
#define UKE_ICE_REG_ADVANCED_CONTROL 0x1000u
#define UKE_ICE_LOW_POWER_ENABLE     0x00007000u
#define UKE_ICE_OPTIMIZATION_ENABLE  0x0D807100u
#define UKE_ICE_REG_CRYPTOCFG(slot)  (0x4040u + 0x80u * (slot))
#define UKE_ICE_CFG_ENABLE           (1u << 31)
#define UKE_ICE_CFG_AES_256_XTS      (3u << 8)
#define UKE_ICE_HWKM                 0x8000u
#define UKE_ICE_REG_HWKM_VERSION     (UKE_ICE_HWKM + 0x0000u)
#define UKE_ICE_REG_HWKM_TZ_KM_CTL   (UKE_ICE_HWKM + 0x1000u)
#define UKE_ICE_HWKM_DISABLE_CRC     0x6u
#define UKE_ICE_REG_HWKM_TZ_KM_STATUS (UKE_ICE_HWKM + 0x1004u)
#define UKE_ICE_HWKM_V2_READY        0x287u          /* KT clear, boot list 0/1, crypto BIST (7), BIST (9) */
#define UKE_ICE_REG_HWKM_IRQ_STATUS  (UKE_ICE_HWKM + 0x2008u)
#define UKE_ICE_HWKM_CLEAR_RSP_FIFO  (1u << 3)
#define UKE_ICE_REG_HWKM_BBAC0       (UKE_ICE_HWKM + 0x5000u)
#define UKE_ICE_HWKM_BBAC_COUNT      5u
#define UKE_ICE_MIN_LENGTH           (UKE_ICE_REG_HWKM_BBAC0 + UKE_ICE_HWKM_BBAC_COUNT * 4u)
#define UKE_ICE_BIST_TIMEOUT_US      5000u
#define UKE_ICE_BIST_POLL_US         50u
#define UKE_ICE_DATA_UNIT_4096       8u              /* data unit size in 512-byte units */

#define UKE_ICE_OK        0
#define UKE_ICE_ENOTSUP  -10   /* not HWKM v2, fuses block key programming, too small a register span */
#define UKE_ICE_ETIMEOUT -11   /* BIST did not finish */
#define UKE_ICE_EIO      -12   /* CRYPTOCFG did not read back */
#define UKE_ICE_EINVAL   -13
#define UKE_ICE_ENOTREADY -14  /* UkeIceEnable not done since the last controller enable */
/* plus the UKE_SCM_* results of the secure calls */

typedef struct _UKE_ICE_IO {
    void* Ctx;
    uint32_t (*Read)(void* ctx, uint32_t offset);        /* offsets relative to the ICE base */
    void (*Write)(void* ctx, uint32_t offset, uint32_t value);
    void (*DelayUs)(void* ctx, uint32_t us);
} UKE_ICE_IO;

typedef struct _UKE_ICE {
    UKE_ICE_IO Io;
    uint32_t   Length;          /* bytes of the ICE register span */
    uint32_t   Version;
    uint32_t   HwkmIpVersion;
    uint32_t   KmStatus;        /* TZ_KM_STATUS after BIST, for telemetry */
    uint8_t    Supported;       /* HWKM v2, keys not fused off */
    uint8_t    Ready;           /* HWKM initialized since the last UkeIceEnable */
} UKE_ICE;

/* Identify the engine: HWKM v2 (ICE >= 3.2.1), fuses allow key programming, register span large enough */
int UkeIceProbe(UKE_ICE* ice, const UKE_ICE_IO* io, uint32_t length);
/* Low power + optimization, leave legacy mode, wait for BIST, initialize HWKM (Ready on success) */
int UkeIceEnable(UKE_ICE* ice);
/* Controller enable / reset: keys and HWKM state are gone until UkeIceEnable */
void UkeIceInvalidate(UKE_ICE* ice);
/* ICE keyslot -> HWKM slot (2 * slot, + 10 on HWKM IP 2.0) */
int UkeIceTranslateSlot(const UKE_ICE* ice, uint32_t slot, uint32_t* hwkmSlot);
/* Program a wrapped AES-256-XTS key with 4096-byte data units into slot, and enable the slot */
int UkeIceProgramKey(UKE_ICE* ice, const UKE_SCM_OPS* scm, UKE_SCM_SHM* shm, uint32_t slot,
                     const uint8_t* wrappedKey, uint32_t keyLen);
/* Disable the slot, then clear its key in the secure world */
int UkeIceEvictKey(UKE_ICE* ice, const UKE_SCM_OPS* scm, uint32_t slot);

#ifdef __cplusplus
}
#endif
