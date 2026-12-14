// SPDX-License-Identifier: MIT
/*
 * Qualcomm SCM calls needed by inline crypto with hardware-wrapped keys (SMCCC ARM64 convention, SIP owner):
 * call availability, SHM bridge create/delete, ES CONFIG_SET_ICE_KEY_V2 / CLEAR_ICE_KEY / DERIVE_SW_SECRET.
 * Behaviour follows the AuxOS qcom-scm driver (itself derived from Linux qcom_scm).
 *
 * The SMC instruction and the delay are supplied by the caller (UKE_SCM_OPS), so the logic is host-tested
 * against a simulated secure world. Buffers handed to the secure world live in one caller-owned, physically
 * contiguous, uncached 8 KiB area (UKE_SCM_SHM): page 0 carries the key / derive data, page 1 the extended
 * arguments. A bridge covering both pages exists only for the duration of one call.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UKE_SCM_SVC_INFO              0x06u
#define UKE_SCM_INFO_IS_CALL_AVAIL    0x01u
#define UKE_SCM_SVC_MP                0x0Cu
#define UKE_SCM_MP_SHM_BRIDGE_ENABLE  0x1Cu
#define UKE_SCM_MP_SHM_BRIDGE_DELETE  0x1Du
#define UKE_SCM_MP_SHM_BRIDGE_CREATE  0x1Eu
#define UKE_SCM_SVC_ES                0x10u
#define UKE_SCM_ES_SET_ICE_KEY_V2     0x05u
#define UKE_SCM_ES_CLEAR_ICE_KEY      0x06u
#define UKE_SCM_ES_DERIVE_SW_SECRET   0x07u
#define UKE_SCM_SVC_WAITQ             0x24u
#define UKE_SCM_WAITQ_RESUME          0x02u

#define UKE_SCM_VAL 0u
#define UKE_SCM_RO  1u
#define UKE_SCM_RW  2u
/* arginfo: argument count in [3:0], type of argument i in bits [5+2i:4+2i] */
#define UKE_SCM_ARGINFO(n, t0, t1, t2, t3, t4, t5) \
    ((uint32_t)(n) | ((t0) << 4) | ((t1) << 6) | ((t2) << 8) | ((t3) << 10) | ((t4) << 12) | ((t5) << 14))

#define UKE_SCM_SIP_OWNER       2u
#define UKE_SCM_VMID_HLOS       3u
#define UKE_SCM_PERM_RW         0x06u
#define UKE_SCM_SHM_NUM_VM_SHIFT 9u

#define UKE_SCM_WRAPPED_KEY_SIZE 100u
#define UKE_SCM_SW_SECRET_SIZE   32u
#define UKE_SCM_PAGE             4096u
#define UKE_SCM_SHM_SIZE         (2u * UKE_SCM_PAGE)

/* Secure-world return codes in x0 */
#define UKE_SCM_RET_INTERRUPTED  1
#define UKE_SCM_RET_WAITQ_SLEEP  2
#define UKE_SCM_RET_EBUSY_V2     (-12)

/* Results */
#define UKE_SCM_OK        0
#define UKE_SCM_EIO      -1    /* generic secure-world error */
#define UKE_SCM_EINVAL   -2
#define UKE_SCM_ENOTSUP  -3
#define UKE_SCM_ENOMEM   -4
#define UKE_SCM_EBUSY    -5
#define UKE_SCM_ESLEEP   -6    /* the call parked on a secure wait queue: not supported here, fails closed */
#define UKE_SCM_ERETAINED -7   /* bridge delete failed: the shared area must never be reused or freed */

typedef struct _UKE_SCM_OPS {
    void* Ctx;
    /* SMC #0 with x0..x7 = a[0..7]; r[0..3] = x0..x3 on return */
    void (*Smc)(void* ctx, const uint64_t a[8], uint64_t r[4]);
    void (*SleepMs)(void* ctx, uint32_t ms);
} UKE_SCM_OPS;

typedef struct _UKE_SCM_SHM {
    uint8_t* Virt;      /* UKE_SCM_SHM_SIZE bytes, uncached */
    uint64_t Phys;      /* page aligned, physically contiguous */
    uint8_t  Retained;  /* set after a failed bridge delete: unusable from then on */
} UKE_SCM_SHM;

uint32_t UkeScmFunctionId(uint8_t svc, uint8_t cmd, int fast);

/*
 * One call: args[0..n), n <= 10 (arguments 3.. go through the extended page when n > 4, which needs shm).
 * res[0..2] = x1..x3. INTERRUPTED is resumed, V2 EBUSY retried (unless noRetry), WAITQ_SLEEP fails closed.
 */
int UkeScmCall(const UKE_SCM_OPS* ops, UKE_SCM_SHM* shm, uint8_t svc, uint8_t cmd, uint32_t arginfo,
               const uint64_t* args, int noRetry, uint64_t res[3]);

int UkeScmIsAvailable(const UKE_SCM_OPS* ops, uint8_t svc, uint8_t cmd);
int UkeScmBridgeCreate(const UKE_SCM_OPS* ops, uint64_t phys, uint32_t size, uint64_t* handle);
int UkeScmBridgeDelete(const UKE_SCM_OPS* ops, uint64_t handle);

/* Program a 100-byte ephemeral wrapped key into HWKM slot hwkmSlot (already translated) */
int UkeScmIceSetKey(const UKE_SCM_OPS* ops, UKE_SCM_SHM* shm, uint32_t hwkmSlot, const uint8_t* key, uint32_t keyLen);
int UkeScmIceClearKey(const UKE_SCM_OPS* ops, uint32_t hwkmSlot);
/* The 32-byte fscrypt software secret of a wrapped key; out is zeroed on failure */
int UkeScmDeriveSwSecret(const UKE_SCM_OPS* ops, UKE_SCM_SHM* shm, const uint8_t* key, uint32_t keyLen,
                         uint8_t out[UKE_SCM_SW_SECRET_SIZE]);

#ifdef __cplusplus
}
#endif
