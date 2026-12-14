// SPDX-License-Identifier: MIT
#include "uke_ufs_scm.h"

#define REG_ARGS        4u      /* x2..x5 */
#define FIRST_EXT_ARG   3u      /* with more than four arguments, x5 points at arguments 3.. */
#define MAX_ARGS        10u
#define EBUSY_RETRIES   20u
#define EBUSY_WAIT_MS   30u
#define INTERRUPT_LIMIT 100000u

static void scm_zero(void* p, uint32_t n) {
    volatile uint8_t* v = (volatile uint8_t*)p;
    while (n--) {
        *v++ = 0u;
    }
}

static void scm_copy(uint8_t* d, const uint8_t* s, uint32_t n) {
    while (n--) {
        *d++ = *s++;
    }
}

uint32_t UkeScmFunctionId(uint8_t svc, uint8_t cmd, int fast) {
    /* SMCCC: [31] fast, [30] SMC64, [29:24] owner, [15:0] function = svc << 8 | cmd */
    return ((fast ? 1u : 0u) << 31) | (1u << 30) | (UKE_SCM_SIP_OWNER << 24) | ((uint32_t)svc << 8) | cmd;
}

static int remap(int64_t e) {
    switch (e) {
    case 0: return UKE_SCM_OK;
    case -1: return UKE_SCM_EIO;
    case -2: case -3: return UKE_SCM_EINVAL;
    case -4: return UKE_SCM_ENOTSUP;
    case -5: return UKE_SCM_ENOMEM;
    case UKE_SCM_RET_EBUSY_V2: return UKE_SCM_EBUSY;
    default: return UKE_SCM_EINVAL;
    }
}

/* One SMC, resubmitting while the secure world reports INTERRUPTED (x0 carries the resume token) */
static void invoke(const UKE_SCM_OPS* ops, const uint64_t call[8], uint64_t r[4]) {
    uint64_t cur[8];
    uint32_t n = 0u;
    for (unsigned int i = 0u; i < 8u; ++i) {
        cur[i] = call[i];
    }
    for (;;) {
        ops->Smc(ops->Ctx, cur, r);
        if ((int64_t)r[0] != UKE_SCM_RET_INTERRUPTED || ++n >= INTERRUPT_LIMIT) {
            break;
        }
        cur[0] = r[0];
    }
}

int UkeScmCall(const UKE_SCM_OPS* ops, UKE_SCM_SHM* shm, uint8_t svc, uint8_t cmd, uint32_t arginfo,
               const uint64_t* args, int noRetry, uint64_t res[3]) {
    uint64_t call[8] = {0}, r[4] = {0};
    uint32_t n = arginfo & 0xFu, retry = 0u;

    if (!ops || !ops->Smc || n > MAX_ARGS || (arginfo >> 24) || (n && !args)) {
        return UKE_SCM_EINVAL;
    }
    call[0] = UkeScmFunctionId(svc, cmd, 0);
    call[1] = arginfo;
    for (uint32_t i = 0u; i < REG_ARGS && i < n; ++i) {
        call[2u + i] = args[i];
    }
    if (n > REG_ARGS) {
        uint8_t* ext;
        if (!shm || !shm->Virt || shm->Retained) {
            return UKE_SCM_EINVAL;
        }
        ext = shm->Virt + UKE_SCM_PAGE;
        scm_zero(ext, 64u);
        for (uint32_t i = FIRST_EXT_ARG; i < n; ++i) {
            uint64_t v = args[i];
            for (unsigned int b = 0u; b < 8u; ++b) {
                ext[(i - FIRST_EXT_ARG) * 8u + b] = (uint8_t)(v >> (8u * b));
            }
        }
        call[5] = shm->Phys + UKE_SCM_PAGE;
    }
    for (;;) {
        invoke(ops, call, r);
        if ((int64_t)r[0] == UKE_SCM_RET_WAITQ_SLEEP) {
            return UKE_SCM_ESLEEP;
        }
        if ((int64_t)r[0] != UKE_SCM_RET_EBUSY_V2 || noRetry || retry++ >= EBUSY_RETRIES || !ops->SleepMs) {
            break;
        }
        ops->SleepMs(ops->Ctx, EBUSY_WAIT_MS);
    }
    if (n > REG_ARGS) {
        scm_zero(shm->Virt + UKE_SCM_PAGE, 64u);
    }
    if (res) {
        res[0] = r[1];
        res[1] = r[2];
        res[2] = r[3];
    }
    return remap((int64_t)r[0]);
}

int UkeScmIsAvailable(const UKE_SCM_OPS* ops, uint8_t svc, uint8_t cmd) {
    uint64_t arg = ((uint64_t)UKE_SCM_SIP_OWNER << 24) | ((uint32_t)svc << 8) | cmd, res[3] = {0};
    return UkeScmCall(ops, (UKE_SCM_SHM*)0, UKE_SCM_SVC_INFO, UKE_SCM_INFO_IS_CALL_AVAIL,
                      UKE_SCM_ARGINFO(1, 0, 0, 0, 0, 0, 0), &arg, 0, res) == UKE_SCM_OK && res[0] != 0u;
}

int UkeScmBridgeCreate(const UKE_SCM_OPS* ops, uint64_t phys, uint32_t size, uint64_t* handle) {
    uint64_t args[4], res[3] = {0};
    int r;

    if (!handle || !size || (phys & (UKE_SCM_PAGE - 1u)) || (size & (UKE_SCM_PAGE - 1u)) ||
        phys > UINT64_MAX - (size - 1u)) {
        return UKE_SCM_EINVAL;
    }
    args[0] = phys | UKE_SCM_PERM_RW;                           /* pfn and non-secure permissions */
    args[1] = phys | UKE_SCM_PERM_RW;                           /* ipfn and secure permissions */
    args[2] = (uint64_t)size | (1ull << UKE_SCM_SHM_NUM_VM_SHIFT);
    args[3] = UKE_SCM_VMID_HLOS;
    r = UkeScmCall(ops, (UKE_SCM_SHM*)0, UKE_SCM_SVC_MP, UKE_SCM_MP_SHM_BRIDGE_CREATE,
                   UKE_SCM_ARGINFO(4, 0, 0, 0, 0, 0, 0), args, 0, res);
    if (r == UKE_SCM_OK && res[0] != 0u) {
        r = UKE_SCM_EIO;
    }
    if (r == UKE_SCM_OK) {
        *handle = res[1];
    }
    return r;
}

int UkeScmBridgeDelete(const UKE_SCM_OPS* ops, uint64_t handle) {
    return UkeScmCall(ops, (UKE_SCM_SHM*)0, UKE_SCM_SVC_MP, UKE_SCM_MP_SHM_BRIDGE_DELETE,
                      UKE_SCM_ARGINFO(1, 0, 0, 0, 0, 0, 0), &handle, 0, (uint64_t*)0);
}

/* Bridge the shared area, run fn, delete the bridge; a failed delete marks the area retained */
static int bridged(const UKE_SCM_OPS* ops, UKE_SCM_SHM* shm, int (*fn)(const UKE_SCM_OPS*, UKE_SCM_SHM*, void*),
                   void* arg) {
    uint64_t handle = 0;
    int r, d;

    if (!shm || !shm->Virt || shm->Retained) {
        return UKE_SCM_EINVAL;
    }
    r = UkeScmBridgeCreate(ops, shm->Phys, UKE_SCM_SHM_SIZE, &handle);
    if (r) {
        scm_zero(shm->Virt, UKE_SCM_SHM_SIZE);
        return r;
    }
    r = fn(ops, shm, arg);
    d = UkeScmBridgeDelete(ops, handle);
    if (d) {
        shm->Retained = 1u;     /* the secure world may still reach it: never reuse, never free */
        return UKE_SCM_ERETAINED;
    }
    scm_zero(shm->Virt, UKE_SCM_SHM_SIZE);
    return r;
}

struct set_key_arg {
    uint32_t slot;
    const uint8_t* key;
};

static int do_set_key(const UKE_SCM_OPS* ops, UKE_SCM_SHM* shm, void* p) {
    const struct set_key_arg* a = (const struct set_key_arg*)p;
    uint64_t args[6];
    scm_zero(shm->Virt, UKE_SCM_PAGE);
    scm_copy(shm->Virt, a->key, UKE_SCM_WRAPPED_KEY_SIZE);
    args[0] = a->slot;
    args[1] = shm->Phys;
    args[2] = UKE_SCM_WRAPPED_KEY_SIZE;
    args[3] = args[4] = args[5] = 0u;
    return UkeScmCall(ops, shm, UKE_SCM_SVC_ES, UKE_SCM_ES_SET_ICE_KEY_V2,
                      UKE_SCM_ARGINFO(6, UKE_SCM_VAL, UKE_SCM_RW, UKE_SCM_VAL, UKE_SCM_VAL, UKE_SCM_VAL, UKE_SCM_VAL),
                      args, 1, (uint64_t*)0);
}

int UkeScmIceSetKey(const UKE_SCM_OPS* ops, UKE_SCM_SHM* shm, uint32_t hwkmSlot, const uint8_t* key, uint32_t keyLen) {
    struct set_key_arg a;
    if (!key || keyLen != UKE_SCM_WRAPPED_KEY_SIZE) {
        return UKE_SCM_EINVAL;
    }
    a.slot = hwkmSlot;
    a.key = key;
    return bridged(ops, shm, do_set_key, &a);
}

int UkeScmIceClearKey(const UKE_SCM_OPS* ops, uint32_t hwkmSlot) {
    uint64_t args[2] = {hwkmSlot, 0u};
    return UkeScmCall(ops, (UKE_SCM_SHM*)0, UKE_SCM_SVC_ES, UKE_SCM_ES_CLEAR_ICE_KEY,
                      UKE_SCM_ARGINFO(2, 0, 0, 0, 0, 0, 0), args, 1, (uint64_t*)0);
}

struct derive_arg {
    const uint8_t* key;
    uint8_t* out;
};

#define DERIVE_SPAN 128u    /* input rounded up to 64 bytes, output right after it */

static int do_derive(const UKE_SCM_OPS* ops, UKE_SCM_SHM* shm, void* p) {
    const struct derive_arg* a = (const struct derive_arg*)p;
    uint64_t args[4];
    int r;
    scm_zero(shm->Virt, UKE_SCM_PAGE);
    scm_copy(shm->Virt, a->key, UKE_SCM_WRAPPED_KEY_SIZE);
    args[0] = shm->Phys;
    args[1] = UKE_SCM_WRAPPED_KEY_SIZE;
    args[2] = shm->Phys + DERIVE_SPAN;
    args[3] = UKE_SCM_SW_SECRET_SIZE;
    r = UkeScmCall(ops, shm, UKE_SCM_SVC_ES, UKE_SCM_ES_DERIVE_SW_SECRET,
                   UKE_SCM_ARGINFO(4, UKE_SCM_RW, UKE_SCM_VAL, UKE_SCM_RW, UKE_SCM_VAL, 0, 0), args, 0, (uint64_t*)0);
    if (r == UKE_SCM_OK) {
        scm_copy(a->out, shm->Virt + DERIVE_SPAN, UKE_SCM_SW_SECRET_SIZE);
    }
    return r;
}

int UkeScmDeriveSwSecret(const UKE_SCM_OPS* ops, UKE_SCM_SHM* shm, const uint8_t* key, uint32_t keyLen,
                         uint8_t out[UKE_SCM_SW_SECRET_SIZE]) {
    struct derive_arg a;
    int r;
    if (!out) {
        return UKE_SCM_EINVAL;
    }
    scm_zero(out, UKE_SCM_SW_SECRET_SIZE);
    if (!key || keyLen != UKE_SCM_WRAPPED_KEY_SIZE) {
        return UKE_SCM_EINVAL;
    }
    a.key = key;
    a.out = out;
    r = bridged(ops, shm, do_derive, &a);
    if (r) {
        scm_zero(out, UKE_SCM_SW_SECRET_SIZE);
    }
    return r;
}
