// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/uke_ufs_hw.h"
#include "../src/uke_ufs_codec.h"
#include "../src/uke_ufs_crypto.h"
#include "../src/uke_ufs_ice.h"
#include "../src/uke_ufs_handoff.h"
#include "../src/uke_ufs_vlun.h"
#include <stdlib.h>

static unsigned int checks;
#define CHECK(condition) do { assert(condition); ++checks; } while (0)

static void test_crypto(void) {
    UKE_UFSHCI_UTRD utrd;
    UKE_UFS_CRYPTO_CAP cap;
    UKE_UFS_CRYPTO_TABLE t;
    const uint8_t id1[16] = {1, 2, 3}, id2[16] = {9}, zero[16] = {0};
    uint32_t entries[3] = {
        (UFS_CRYPTO_KEY_256 << 16) | (0x01u << 8) | UFS_CRYPTO_ALG_AES_XTS,                    /* 512 B only */
        (2u << 16) | (UFS_CRYPTO_DU_4096 << 8) | UFS_CRYPTO_ALG_AES_XTS,                         /* 128-bit key */
        (UFS_CRYPTO_KEY_256 << 16) | ((UFS_CRYPTO_DU_4096 | 1u) << 8) | UFS_CRYPTO_ALG_AES_XTS,
    };
    uint32_t meta, fbe, fbe2, h;
    uint8_t cci = 0xEEu, slot;
    uint64_t dun = 0;

    /* capabilities: crypto bit, count bounds, AES-256-XTS with 4096-byte data units */
    CHECK(UkeUfsParseCryptoCap(UFS_CAP_CRYPTO_SUPPORT, (15u << 8) | 3u, entries, 3u, &cap));
    CHECK(cap.NumSlots == 16u && cap.CapIndex == 2u);
    CHECK(!UkeUfsParseCryptoCap(0u, (15u << 8) | 3u, entries, 3u, &cap));
    CHECK(!UkeUfsParseCryptoCap(UFS_CAP_CRYPTO_SUPPORT, (15u << 8) | 2u, entries, 3u, &cap));
    CHECK(!UkeUfsParseCryptoCap(UFS_CAP_CRYPTO_SUPPORT, (15u << 8) | 4u, entries, 3u, &cap));
    CHECK(!UkeUfsParseCryptoCap(UFS_CAP_CRYPTO_SUPPORT, 15u << 8, entries, 3u, &cap));

    /* UTRD: CE = Dw0 bit 23, CCI = Dw0[7:0], DUN little-endian in Dw1 (low) and Dw3 (high); rest untouched */
    UkeUfsEncodeUtrd(&utrd, 0x123456780ull, 2u, 0x80u, 0x80u, 0x100u, 3u);
    {
        UKE_UFSHCI_UTRD plain = utrd;
        const uint8_t* b = (const uint8_t*)&utrd;
        CHECK(!(utrd.Dw0 & UFS_UTRD_DW0_CE) && !(utrd.Dw0 & 0xFFu) && !utrd.Dw1 && !utrd.Dw3);
        UkeUfsEncodeUtrdCrypto(&utrd, 0x0Bu, 0x0000002A00000007ull);
        CHECK(b[0] == 0x0Bu && (b[2] & 0x80u) && b[4] == 0x07u && b[7] == 0 && b[12] == 0x2Au && b[15] == 0);
        CHECK((utrd.Dw0 & ~(UFS_UTRD_DW0_CE | 0xFFu)) == plain.Dw0 && utrd.Dw2 == plain.Dw2);
        CHECK(memcmp(&utrd.UcdBa, &plain.UcdBa, 16u) == 0);
    }

    /* binding rules */
    UkeUfsCryptoInit(&t, 16u);
    CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_METADATA, 16u, 0u, 1000u, 500u, NULL, &meta) == UKE_UFS_CRYPTO_EINVAL);
    CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_METADATA, 0u, 0u, 1000u, 0u, NULL, &meta) == UKE_UFS_CRYPTO_EINVAL);
    CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_METADATA, 0u, 0u, UINT64_MAX, 2u, NULL, &meta) == UKE_UFS_CRYPTO_EINVAL);
    CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_METADATA, 0u, 0u, 1000u, 500u, id1, &meta) == UKE_UFS_CRYPTO_EINVAL);
    CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_FBE, 1u, 0u, 1000u, 500u, zero, &fbe) == UKE_UFS_CRYPTO_EINVAL);
    CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_METADATA, 0u, 0u, 1000u, 500u, NULL, &meta) == UKE_UFS_CRYPTO_OK);
    CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_METADATA, 2u, 0u, 1000u, 500u, NULL, &h) == UKE_UFS_CRYPTO_EBUSY);
    CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_FBE, 0u, 0u, 1000u, 500u, id1, &fbe) == UKE_UFS_CRYPTO_EBUSY);
    CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_FBE, 1u, 0u, 1000u, 500u, id1, &fbe) == UKE_UFS_CRYPTO_OK);
    CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_FBE, 2u, 0u, 1000u, 500u, id1, &h) == UKE_UFS_CRYPTO_EBUSY);
    CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_FBE, 2u, 0u, 1000u, 500u, id2, &fbe2) == UKE_UFS_CRYPTO_OK);
    CHECK(UkeUfsCryptoFindFbe(&t, id2, &h) == UKE_UFS_CRYPTO_OK && h == fbe2);
    CHECK(UkeUfsCryptoSlot(&t, fbe, &slot) == UKE_UFS_CRYPTO_OK && slot == 1u);

    /* metadata: transparent for reads inside the partition, DUN relative to its start */
    CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1000u, 8u, 0, &cci, &dun) == UKE_UFS_CRYPTO_ENOTREADY);
    CHECK(UkeUfsCryptoMarkProgrammed(&t, meta) == UKE_UFS_CRYPTO_OK);
    CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1000u, 8u, 0, &cci, &dun) == 1 && cci == 0u && dun == 0u);
    CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1492u, 8u, 0, &cci, &dun) == 1 && dun == 492u);
    CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 992u, 8u, 0, &cci, &dun) == 0);       /* just before */
    CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1500u, 8u, 0, &cci, &dun) == 0);      /* just after */
    CHECK(UkeUfsCryptoMetadataFor(&t, 1u, 1000u, 8u, 0, &cci, &dun) == 0);      /* other LUN */
    CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 996u, 8u, 0, &cci, &dun) == UKE_UFS_CRYPTO_ERANGE);
    CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1496u, 8u, 0, &cci, &dun) == UKE_UFS_CRYPTO_ERANGE);
    CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1000u, 8u, 1, &cci, &dun) == UKE_UFS_CRYPTO_EINVAL);
    CHECK(UkeUfsCryptoMetadataFor(&t, 0u, UINT64_MAX - 2u, 8u, 0, &cci, &dun) == UKE_UFS_CRYPTO_EINVAL);
    /* writes: only inside one writable range (partition blocks 100..149 and 200..203) */
    {
        static UKE_WRITE_LIST wl;
        wl.Count = 2u;
        wl.Ranges[0] = (UKE_WRITE_RANGE){100u, 50u};
        wl.Ranges[1] = (UKE_WRITE_RANGE){200u, 4u};
        t.Writable = &wl;
        dun = 0u;
        CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1100u, 50u, 1, &cci, &dun) == 1 && cci == 0u && dun == 100u);
        CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1200u, 4u, 1, &cci, &dun) == 1 && dun == 200u);
        CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1099u, 2u, 1, &cci, &dun) == UKE_UFS_CRYPTO_EINVAL);
        CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1149u, 2u, 1, &cci, &dun) == UKE_UFS_CRYPTO_EINVAL);
        CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1140u, 64u, 1, &cci, &dun) == UKE_UFS_CRYPTO_EINVAL);
        CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1000u, 8u, 1, &cci, &dun) == UKE_UFS_CRYPTO_EINVAL);
        CHECK(UkeUfsCryptoMetadataFor(&t, 1u, 1100u, 8u, 1, &cci, &dun) == 0);   /* other LUN: not here */
        UkeUfsCryptoRevokeAll(&t);
        CHECK(t.Writable == &wl);           /* the list outlives the bindings */
        CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_METADATA, 0u, 0u, 1000u, 500u, NULL, &meta) == UKE_UFS_CRYPTO_OK);
        CHECK(UkeUfsCryptoMarkProgrammed(&t, meta) == UKE_UFS_CRYPTO_OK);
        CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_FBE, 1u, 0u, 1000u, 500u, id1, &fbe) == UKE_UFS_CRYPTO_OK);
        t.Writable = NULL;
        CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1100u, 8u, 1, &cci, &dun) == UKE_UFS_CRYPTO_EINVAL);
    }

    /* FBE: handle, purpose, range, write, DUN carry, programming */
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe, 0u, 1100u, 4u, 0x500000010ull, 0, &cci) == UKE_UFS_CRYPTO_ENOTREADY);
    CHECK(UkeUfsCryptoMarkProgrammed(&t, fbe) == UKE_UFS_CRYPTO_OK);
    cci = 0xEEu;
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe, 0u, 1100u, 4u, 0x500000010ull, 0, &cci) == UKE_UFS_CRYPTO_OK && cci == 1u);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, meta, 0u, 1100u, 4u, 0x10u, 0, &cci) == UKE_UFS_CRYPTO_ESTALE);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe, 0u, 1100u, 4u, 0x10u, 1, &cci) == UKE_UFS_CRYPTO_EINVAL);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe, 0u, 1100u, 0u, 0x10u, 0, &cci) == UKE_UFS_CRYPTO_EINVAL);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe, 0u, 1100u, 2u, 0x5FFFFFFFFull, 0, &cci) == UKE_UFS_CRYPTO_EINVAL);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe, 0u, 1100u, 1u, 0x5FFFFFFFFull, 0, &cci) == UKE_UFS_CRYPTO_OK);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe, 0u, 1497u, 4u, 0x10u, 0, &cci) == UKE_UFS_CRYPTO_ERANGE);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe, 0u, 999u, 1u, 0x10u, 0, &cci) == UKE_UFS_CRYPTO_ERANGE);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe, 2u, 1100u, 1u, 0x10u, 0, &cci) == UKE_UFS_CRYPTO_ERANGE);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe, 0u, UINT64_MAX, 2u, 0x10u, 0, &cci) == UKE_UFS_CRYPTO_EINVAL);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe ^ 0x100u, 0u, 1100u, 1u, 0x10u, 0, &cci) == UKE_UFS_CRYPTO_ESTALE);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, 0u, 0u, 1100u, 1u, 0x10u, 0, &cci) == UKE_UFS_CRYPTO_ESTALE);

    /* reset: every key must be programmed again; revoke: every handle goes stale */
    UkeUfsCryptoReset(&t);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe, 0u, 1100u, 1u, 0x10u, 0, &cci) == UKE_UFS_CRYPTO_ENOTREADY);
    CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1000u, 8u, 0, &cci, &dun) == UKE_UFS_CRYPTO_ENOTREADY);
    UkeUfsCryptoRevokeAll(&t);
    CHECK(UkeUfsCryptoMarkProgrammed(&t, fbe) == UKE_UFS_CRYPTO_ESTALE);
    CHECK(UkeUfsCryptoCheckFbeRead(&t, fbe, 0u, 1100u, 1u, 0x10u, 0, &cci) == UKE_UFS_CRYPTO_ESTALE);
    CHECK(UkeUfsCryptoMetadataFor(&t, 0u, 1000u, 8u, 0, &cci, &dun) == 0);
    CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_FBE, 1u, 0u, 1000u, 500u, id1, &h) == UKE_UFS_CRYPTO_OK && h != fbe);
    CHECK(t.NumSlots == 16u);

    /* CDB ranges and the ordinary-request decision */
    {
        const uint8_t r6[6] = {0x08u, 0x01u, 0x02u, 0x03u, 0x00u, 0x00u};
        const uint8_t r10[10] = {0x28u, 0, 0, 0, 0x03u, 0xE8u, 0, 0, 0x08u, 0};
        const uint8_t w10[10] = {0x2Au, 0, 0, 0, 0x03u, 0xE8u, 0, 0, 0x08u, 0};
        const uint8_t r12[12] = {0xA8u, 0, 0, 0, 0x05u, 0xD4u, 0, 0, 0, 0x10u, 0, 0};
        const uint8_t r16[16] = {0x88u, 0, 0, 0, 0, 0x01u, 0, 0, 0, 0x02u, 0, 0, 0, 0x04u, 0, 0};
        const uint8_t inq[6] = {0x12u, 0, 0, 0, 36u, 0};
        uint64_t lba = 0;
        uint32_t blocks = 0;
        CHECK(UkeUfsCdbRwRange(r6, 6u, &lba, &blocks) == 1 && lba == 0x10203u && blocks == 256u);
        CHECK(UkeUfsCdbRwRange(r10, 10u, &lba, &blocks) == 1 && lba == 1000u && blocks == 8u);
        CHECK(UkeUfsCdbRwRange(w10, 10u, &lba, &blocks) == 2);
        CHECK(UkeUfsCdbRwRange(r12, 12u, &lba, &blocks) == 1 && lba == 1492u && blocks == 16u);
        CHECK(UkeUfsCdbRwRange(r16, 16u, &lba, &blocks) == 1 && lba == 0x100000002ull && blocks == 4u);
        CHECK(UkeUfsCdbRwRange(r16, 10u, &lba, &blocks) == 0);
        CHECK(UkeUfsCdbRwRange(inq, 6u, &lba, &blocks) == 0);

        CHECK(UkeUfsCryptoBind(&t, UKE_UFS_KEY_METADATA, 0u, 0u, 1000u, 500u, NULL, &meta) == UKE_UFS_CRYPTO_OK);
        CHECK(UkeUfsCryptoForCdb(&t, 0u, r10, 10u, 8u * 4096u, &cci, &dun) == UKE_UFS_CRYPTO_ENOTREADY);
        CHECK(UkeUfsCryptoMarkProgrammed(&t, meta) == UKE_UFS_CRYPTO_OK);
        CHECK(UkeUfsCryptoForCdb(&t, 0u, r10, 10u, 8u * 4096u, &cci, &dun) == 1 && cci == 0u && dun == 0u);
        CHECK(UkeUfsCryptoForCdb(&t, 0u, r12, 10u, 16u * 4096u, &cci, &dun) == 0);         /* short CDB: not a read */
        CHECK(UkeUfsCryptoForCdb(&t, 0u, r10, 10u, 8u * 4096u - 512u, &cci, &dun) == UKE_UFS_CRYPTO_EINVAL);
        CHECK(UkeUfsCryptoForCdb(&t, 0u, w10, 10u, 8u * 4096u, &cci, &dun) == UKE_UFS_CRYPTO_EINVAL);
        CHECK(UkeUfsCryptoForCdb(&t, 0u, inq, 6u, 36u, &cci, &dun) == 0);
        CHECK(UkeUfsCryptoForCdb(&t, 0u, r16, 16u, 4u * 4096u, &cci, &dun) == 0);         /* far past it */
        CHECK(UkeUfsCryptoForCdb(&t, 1u, r10, 10u, 8u * 4096u, &cci, &dun) == 0);
    }
}

/* ---- simulated secure world: SHM bridges, ES ICE calls, call-availability ---- */
#define TZ_PHYS 0x88000000ull
static struct tz {
    uint8_t* mem;               /* the shared area, seen at TZ_PHYS */
    uint64_t bridge;            /* active bridge handle (0 = none) */
    uint64_t bridgeBase, bridgeSize;
    uint64_t nextHandle;
    unsigned calls, interrupts, busy, sleepOnce, failDelete, ms;
    int64_t setKeyRet;
    uint8_t slotKey[64][100];
    uint8_t slotSet[64];
    uint32_t lastFn;
} tz;

static uint8_t* tz_map(uint64_t pa, uint64_t len) {
    /* the secure world only touches memory inside the active bridge */
    if (!tz.bridge || pa < tz.bridgeBase || pa + len > tz.bridgeBase + tz.bridgeSize) {
        return NULL;
    }
    return tz.mem + (pa - TZ_PHYS);
}

static void tz_smc(void* ctx, const uint64_t a[8], uint64_t r[4]) {
    uint32_t fn = (uint32_t)a[0] & 0xFFFFu;
    (void)ctx;
    tz.calls++;
    r[0] = r[1] = r[2] = r[3] = 0u;
    if (a[0] <= 1u) {                            /* resume after INTERRUPTED */
        fn = tz.lastFn;
    } else {
        CHECK(((uint32_t)a[0] >> 24) == ((1u << 6) | UKE_SCM_SIP_OWNER));   /* std call, SMC64, SIP */
        tz.lastFn = fn;
    }
    if (tz.interrupts) {
        tz.interrupts--;
        r[0] = UKE_SCM_RET_INTERRUPTED;
        return;
    }
    if (tz.sleepOnce) {
        tz.sleepOnce = 0;
        r[0] = UKE_SCM_RET_WAITQ_SLEEP;
        return;
    }
    if (tz.busy) {
        tz.busy--;
        r[0] = (uint64_t)(int64_t)UKE_SCM_RET_EBUSY_V2;
        return;
    }
    switch (fn) {
    case (UKE_SCM_SVC_INFO << 8) | UKE_SCM_INFO_IS_CALL_AVAIL:
        r[1] = (a[2] & 0xFF00u) == (UKE_SCM_SVC_ES << 8) || (a[2] & 0xFF00u) == (UKE_SCM_SVC_MP << 8);
        break;
    case (UKE_SCM_SVC_MP << 8) | UKE_SCM_MP_SHM_BRIDGE_CREATE:
        CHECK((a[1] & 0xFu) == 4u && a[2] == a[3] && (a[2] & 0xFFFu) == UKE_SCM_PERM_RW);
        /* size | one VM in the flags, owner VM HLOS */
        CHECK(a[5] == UKE_SCM_VMID_HLOS && (a[4] & 0xFFFu) == (1u << UKE_SCM_SHM_NUM_VM_SHIFT));
        CHECK(!tz.bridge);
        tz.bridge = ++tz.nextHandle;
        tz.bridgeBase = a[2] & ~0xFFFull;
        tz.bridgeSize = a[4] & ~0xFFFull;
        r[2] = tz.bridge;
        break;
    case (UKE_SCM_SVC_MP << 8) | UKE_SCM_MP_SHM_BRIDGE_DELETE:
        CHECK(a[2] == tz.bridge);
        if (tz.failDelete) {
            r[0] = (uint64_t)-1;
            break;
        }
        tz.bridge = 0;
        break;
    case (UKE_SCM_SVC_ES << 8) | UKE_SCM_ES_SET_ICE_KEY_V2: {
        /* 6 arguments: x2..x4 = slot, buffer, size; x5 -> extended arguments 3..5 */
        const uint8_t* ext = tz_map(a[5], 24u);
        const uint8_t* key = tz_map(a[3], a[4]);
        CHECK((a[1] & 0xFu) == 6u && ((a[1] >> 6) & 3u) == UKE_SCM_RW);
        if (!ext || !key || a[4] != 100u || a[2] >= 64u) {
            r[0] = (uint64_t)-2;
            break;
        }
        for (int i = 0; i < 24; ++i) {
            CHECK(ext[i] == 0u);
        }
        if (tz.setKeyRet) {
            r[0] = (uint64_t)tz.setKeyRet;
            break;
        }
        memcpy(tz.slotKey[a[2]], key, 100u);
        tz.slotSet[a[2]] = 1u;
        break;
    }
    case (UKE_SCM_SVC_ES << 8) | UKE_SCM_ES_CLEAR_ICE_KEY:
        if (a[2] >= 64u) {
            r[0] = (uint64_t)-2;
            break;
        }
        tz.slotSet[a[2]] = 0u;
        memset(tz.slotKey[a[2]], 0, 100u);
        break;
    case (UKE_SCM_SVC_ES << 8) | UKE_SCM_ES_DERIVE_SW_SECRET: {
        const uint8_t* in = tz_map(a[2], a[3]);
        uint8_t* out = tz_map(a[4], a[5]);
        if (!in || !out || a[3] != 100u || a[5] != 32u || a[4] < a[2] + a[3]) {
            r[0] = (uint64_t)-2;
            break;
        }
        for (int i = 0; i < 32; ++i) {
            out[i] = (uint8_t)(in[i] ^ in[i + 32] ^ 0x5Au);
        }
        break;
    }
    default:
        r[0] = (uint64_t)-4;
    }
}

static void tz_sleep(void* ctx, uint32_t ms) {
    (void)ctx;
    tz.ms += ms;
}

/* ---- ICE register model ---- */
static struct icem {
    uint32_t regs[0x18000 / 4];
    unsigned bistPolls;         /* BIST busy for this many status reads */
    int hwkmBeforeLegacyOff;    /* HWKM touched while still in legacy mode */
    uint32_t cfgMask;           /* bits that stick in CRYPTOCFG */
} icem;

static uint32_t ice_rd(void* ctx, uint32_t off) {
    (void)ctx;
    if (off >= UKE_ICE_HWKM && (icem.regs[UKE_ICE_REG_CONTROL / 4] & UKE_ICE_LEGACY_MODE)) {
        icem.hwkmBeforeLegacyOff = 1;
    }
    if (off == UKE_ICE_REG_BIST_STATUS && icem.bistPolls) {
        icem.bistPolls--;
        return UKE_ICE_BIST_BUSY;
    }
    return icem.regs[off / 4];
}

static void ice_wr(void* ctx, uint32_t off, uint32_t v) {
    (void)ctx;
    if (off >= UKE_ICE_HWKM && (icem.regs[UKE_ICE_REG_CONTROL / 4] & UKE_ICE_LEGACY_MODE)) {
        icem.hwkmBeforeLegacyOff = 1;
    }
    if (off >= 0x4040u && off < 0x4040u + 0x80u * 64u) {
        v &= icem.cfgMask;
    }
    icem.regs[off / 4] = v;
}

static void ice_delay(void* ctx, uint32_t us) {
    (void)ctx;
    (void)us;
}

static void test_scm_ice(void) {
    static uint8_t area[UKE_SCM_SHM_SIZE];
    UKE_SCM_OPS ops = {NULL, tz_smc, tz_sleep};
    UKE_SCM_SHM shm = {area, TZ_PHYS, 0};
    UKE_ICE_IO io = {NULL, ice_rd, ice_wr, ice_delay};
    UKE_ICE ice;
    uint8_t key[100], secret[32];
    uint64_t res[3];
    uint32_t hwkm;

    memset(&tz, 0, sizeof(tz));
    tz.mem = area;
    for (int i = 0; i < 100; ++i) {
        key[i] = (uint8_t)(i * 7 + 1);
    }
    CHECK(UkeScmFunctionId(UKE_SCM_SVC_ES, UKE_SCM_ES_SET_ICE_KEY_V2, 0) == 0x42001005u);
    CHECK(UkeScmFunctionId(UKE_SCM_SVC_INFO, UKE_SCM_INFO_IS_CALL_AVAIL, 1) == 0xC2000601u);
    CHECK(UKE_SCM_ARGINFO(6, UKE_SCM_VAL, UKE_SCM_RW, 0, 0, 0, 0) == 0x86u);
    CHECK(UkeScmIsAvailable(&ops, UKE_SCM_SVC_ES, UKE_SCM_ES_SET_ICE_KEY_V2));
    CHECK(!UkeScmIsAvailable(&ops, 0x30u, 1u));

    /* INTERRUPTED is resumed, EBUSY retried with a 30 ms back-off, WAITQ sleep fails closed */
    tz.interrupts = 3;
    CHECK(UkeScmIsAvailable(&ops, UKE_SCM_SVC_ES, UKE_SCM_ES_DERIVE_SW_SECRET));
    tz.busy = 2;
    CHECK(UkeScmIsAvailable(&ops, UKE_SCM_SVC_ES, UKE_SCM_ES_DERIVE_SW_SECRET) && tz.ms == 60u);
    tz.busy = 30;
    CHECK(UkeScmCall(&ops, NULL, UKE_SCM_SVC_INFO, 1, UKE_SCM_ARGINFO(1, 0, 0, 0, 0, 0, 0),
                     (const uint64_t[]){0}, 0, res) == UKE_SCM_EBUSY);
    tz.busy = 0;
    tz.sleepOnce = 1;
    CHECK(UkeScmCall(&ops, NULL, UKE_SCM_SVC_INFO, 1, UKE_SCM_ARGINFO(1, 0, 0, 0, 0, 0, 0),
                     (const uint64_t[]){0}, 0, res) == UKE_SCM_ESLEEP);
    CHECK(UkeScmCall(&ops, NULL, UKE_SCM_SVC_ES, 5, UKE_SCM_ARGINFO(6, 0, 0, 0, 0, 0, 0),
                     (const uint64_t[6]){0}, 1, res) == UKE_SCM_EINVAL);       /* > 4 args need the area */

    /* wrapped key: only reachable through the bridge, area zeroed and bridge gone afterwards */
    CHECK(UkeScmIceSetKey(&ops, &shm, 12u, key, 100u) == UKE_SCM_OK);
    CHECK(tz.slotSet[12] && !memcmp(tz.slotKey[12], key, 100u) && !tz.bridge);
    {
        uint8_t any = 0u;
        for (unsigned i = 0; i < sizeof(area); ++i) {
            any |= area[i];
        }
        CHECK(any == 0u);
    }
    CHECK(UkeScmIceSetKey(&ops, &shm, 12u, key, 99u) == UKE_SCM_EINVAL);
    tz.setKeyRet = -1;
    CHECK(UkeScmIceSetKey(&ops, &shm, 14u, key, 100u) == UKE_SCM_EIO && !tz.slotSet[14] && !tz.bridge);
    tz.setKeyRet = 0;
    CHECK(UkeScmIceClearKey(&ops, 12u) == UKE_SCM_OK && !tz.slotSet[12]);

    /* derive: 32 bytes back, zeroed on failure */
    CHECK(UkeScmDeriveSwSecret(&ops, &shm, key, 100u, secret) == UKE_SCM_OK);
    CHECK(secret[0] == (uint8_t)(key[0] ^ key[32] ^ 0x5Au) && secret[31] == (uint8_t)(key[31] ^ key[63] ^ 0x5Au));
    tz.sleepOnce = 1;
    CHECK(UkeScmDeriveSwSecret(&ops, &shm, key, 100u, secret) == UKE_SCM_ESLEEP && !secret[0] && !tz.bridge);

    /* a failed bridge delete retains the area for good */
    tz.failDelete = 1;
    CHECK(UkeScmIceSetKey(&ops, &shm, 16u, key, 100u) == UKE_SCM_ERETAINED && shm.Retained);
    tz.failDelete = 0;
    tz.bridge = 0;
    CHECK(UkeScmIceSetKey(&ops, &shm, 16u, key, 100u) == UKE_SCM_EINVAL);
    shm.Retained = 0;
    memset(area, 0, sizeof(area));

    /* ICE: version gate, fuses, span */
    memset(&icem, 0, sizeof(icem));
    icem.cfgMask = 0xFFFFFFFFu;
    icem.regs[UKE_ICE_REG_VERSION / 4] = 0x03020000u;              /* 3.2.0: HWKM v1 only */
    CHECK(UkeIceProbe(&ice, &io, 0x18000u) == UKE_ICE_ENOTSUP);
    icem.regs[UKE_ICE_REG_VERSION / 4] = 0x04000000u;
    CHECK(UkeIceProbe(&ice, &io, UKE_ICE_MIN_LENGTH - 4u) == UKE_ICE_ENOTSUP);
    icem.regs[UKE_ICE_REG_FUSE_SETTING / 4] = 0x2u;
    CHECK(UkeIceProbe(&ice, &io, 0x18000u) == UKE_ICE_ENOTSUP);
    icem.regs[UKE_ICE_REG_FUSE_SETTING / 4] = 0u;
    CHECK(UkeIceProbe(&ice, &io, 0x18000u) == UKE_ICE_OK && ice.Supported);

    /* enable: legacy mode off before HWKM, BIST wait, HWKM registers, version 2.x */
    icem.regs[UKE_ICE_REG_CONTROL / 4] = UKE_ICE_LEGACY_MODE;
    icem.regs[UKE_ICE_REG_HWKM_VERSION / 4] = 0x02010000u;
    icem.regs[UKE_ICE_REG_HWKM_TZ_KM_STATUS / 4] = UKE_ICE_HWKM_V2_READY;
    icem.bistPolls = 3;
    CHECK(UkeIceTranslateSlot(&ice, 1u, &hwkm) == UKE_ICE_ENOTREADY);
    CHECK(UkeIceEnable(&ice) == UKE_ICE_OK && ice.Ready && !icem.hwkmBeforeLegacyOff);
    CHECK(icem.regs[UKE_ICE_REG_ADVANCED_CONTROL / 4] == (UKE_ICE_LOW_POWER_ENABLE | UKE_ICE_OPTIMIZATION_ENABLE));
    CHECK(icem.regs[UKE_ICE_REG_HWKM_TZ_KM_CTL / 4] == UKE_ICE_HWKM_DISABLE_CRC);
    CHECK(icem.regs[UKE_ICE_REG_HWKM_BBAC0 / 4 + 4] == 0xFFFFFFFFu && ice.KmStatus == UKE_ICE_HWKM_V2_READY);
    CHECK(UkeIceTranslateSlot(&ice, 3u, &hwkm) == UKE_ICE_OK && hwkm == 6u);
    icem.regs[UKE_ICE_REG_HWKM_VERSION / 4] = 0x02000001u;            /* IP 2.0: HWKM slots start at 10 */
    CHECK(UkeIceEnable(&ice) == UKE_ICE_OK);
    CHECK(UkeIceTranslateSlot(&ice, 3u, &hwkm) == UKE_ICE_OK && hwkm == 16u);
    icem.bistPolls = 1000;
    CHECK(UkeIceEnable(&ice) == UKE_ICE_ETIMEOUT && !ice.Ready);
    icem.bistPolls = 0;
    icem.regs[UKE_ICE_REG_HWKM_VERSION / 4] = 0x01000000u;
    CHECK(UkeIceEnable(&ice) == UKE_ICE_ENOTSUP && !ice.Ready);
    icem.regs[UKE_ICE_REG_HWKM_VERSION / 4] = 0x02010000u;
    CHECK(UkeIceEnable(&ice) == UKE_ICE_OK);

    /* program: slot disabled during the secure call, then AES-256-XTS / 4 KiB enabled and read back */
    CHECK(UkeIceProgramKey(&ice, &ops, &shm, 1u, key, 100u) == UKE_ICE_OK);
    CHECK(tz.slotSet[2] && icem.regs[UKE_ICE_REG_CRYPTOCFG(1) / 4] == (UKE_ICE_CFG_ENABLE | (3u << 8) | 8u));
    tz.setKeyRet = -2;
    CHECK(UkeIceProgramKey(&ice, &ops, &shm, 2u, key, 100u) == UKE_SCM_EINVAL);
    CHECK(icem.regs[UKE_ICE_REG_CRYPTOCFG(2) / 4] == 0u);
    tz.setKeyRet = 0;
    icem.cfgMask = 0x7FFFFFFFu;                                         /* enable bit does not stick */
    CHECK(UkeIceProgramKey(&ice, &ops, &shm, 3u, key, 100u) == UKE_ICE_EIO);
    icem.cfgMask = 0xFFFFFFFFu;
    CHECK(UkeIceProgramKey(&ice, &ops, &shm, 400u, key, 100u) == UKE_ICE_EINVAL);
    CHECK(UkeIceEvictKey(&ice, &ops, 1u) == UKE_ICE_OK && !tz.slotSet[2]);
    CHECK(icem.regs[UKE_ICE_REG_CRYPTOCFG(1) / 4] == 0u);
    UkeIceInvalidate(&ice);
    CHECK(UkeIceProgramKey(&ice, &ops, &shm, 1u, key, 100u) == UKE_ICE_ENOTREADY);
}

static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void put64(uint8_t* p, uint64_t v) {
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

/* A page as AuxOS writes it (ufs-key-handoff.h): Warsaw userdata at 14411628544 bytes */
static void handoff_page(uint8_t* page, uint32_t count) {
    memset(page, 0, UKE_HANDOFF_PAGE);
    put32(page, UKE_HANDOFF_MAGIC);
    put32(page + 4, UKE_HANDOFF_VERSION | UKE_HANDOFF_HEADER << 16);
    put32(page + 8, count);
    put32(page + 12, 0u);
    put64(page + 16, 14411628544ull / 512u);
    put64(page + 24, 1000000ull * 8u);
    put32(page + 32, 4096u);
    for (uint32_t i = 0u; i < 16u; ++i) page[36 + i] = (uint8_t)(0xA0u + i);
    for (uint32_t i = 0u; i < count; ++i) {
        uint8_t* e = page + UKE_HANDOFF_HEADER + i * UKE_HANDOFF_ENTRY;
        put32(e, i + 1u);
        put32(e + 4, 100u);
        for (uint32_t j = 0u; j < 16u; ++j) e[8 + j] = i ? (uint8_t)(0x10u * i + j) : 0u;
        for (uint32_t j = 0u; j < 100u; ++j) e[24 + j] = (uint8_t)(i * 7u + j);
    }
}

static void test_handoff(void) {
    static uint8_t page[UKE_HANDOFF_PAGE];
    UKE_HANDOFF h;
    const UKE_HANDOFF_KEY* k;

    handoff_page(page, 3u);
    CHECK(UkeHandoffParse(page, sizeof(page), &h) == UKE_HANDOFF_OK && h.Valid && h.Count == 3u);
    CHECK(h.StartLba == 14411628544ull / 4096u && h.BlockCount == 1000000u && h.Lun == 0u && h.DataUnit == 4096u);
    CHECK(h.PartitionGuid[0] == 0xA0u && h.PartitionGuid[15] == 0xAFu);
    k = UkeHandoffFind(&h, UKE_HANDOFF_ROLE_METADATA);
    CHECK(k && k->Size == 100u && k->Wrapped[0] == 0u && k->Wrapped[99] == 99u && k->KeyId[0] == 0u);
    k = UkeHandoffFind(&h, UKE_HANDOFF_ROLE_DE_USER0);
    CHECK(k && k->Wrapped[0] == 14u && k->KeyId[0] == 0x20u && k->KeyId[15] == 0x2Fu);
    CHECK(UkeHandoffFind(&h, UKE_HANDOFF_ROLE_CE_USER0) == NULL);

    /* empty / consumed page, short buffer */
    memset(page, 0, sizeof(page));
    CHECK(UkeHandoffParse(page, sizeof(page), &h) == UKE_HANDOFF_EMPTY && !h.Valid);
    CHECK(UkeHandoffFind(&h, UKE_HANDOFF_ROLE_METADATA) == NULL);
    handoff_page(page, 3u);
    CHECK(UkeHandoffParse(page, 4095u, &h) == UKE_HANDOFF_EINVAL && !h.Valid);

    /* malformed headers: version, header size, counts, LUN, data unit, extent */
    struct { uint32_t off; uint64_t v; int wide; } bad[] = {
        {4, 3u | UKE_HANDOFF_HEADER << 16, 0}, {4, 1u | 48u << 16, 0}, {8, 0u, 0}, {8, 9u, 0}, {12, 256u, 0},
        {32, 512u, 0}, {16, 0u, 1}, {16, 7u, 1}, {24, 0u, 1}, {24, 12u, 1}, {16, UINT64_MAX - 7u, 1},
    };
    for (unsigned i = 0u; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        handoff_page(page, 3u);
        if (bad[i].wide) put64(page + bad[i].off, bad[i].v); else put32(page + bad[i].off, (uint32_t)bad[i].v);
        CHECK(UkeHandoffParse(page, sizeof(page), &h) == UKE_HANDOFF_EINVAL && !h.Valid && h.Count == 0u);
    }
    /* malformed entries: unknown role, empty or oversize key, duplicate role; nothing of a key survives */
    {
        uint32_t entry[][2] = {{0u, 100u}, {5u, 100u}, {2u, 0u}, {2u, 113u}, {1u, 100u}};
        for (unsigned i = 0u; i < sizeof(entry) / sizeof(entry[0]); ++i) {
            handoff_page(page, 3u);
            put32(page + UKE_HANDOFF_HEADER + 2u * UKE_HANDOFF_ENTRY, entry[i][0]);
            put32(page + UKE_HANDOFF_HEADER + 2u * UKE_HANDOFF_ENTRY + 4u, entry[i][1]);
            CHECK(UkeHandoffParse(page, sizeof(page), &h) == UKE_HANDOFF_EINVAL && !h.Valid);
            CHECK(h.Keys[0].Wrapped[99] == 0u && h.Keys[1].Size == 0u);
        }
    }
    /* trailing entries beyond count are ignored */
    handoff_page(page, 3u);
    put32(page + 8, 1u);
    CHECK(UkeHandoffParse(page, sizeof(page), &h) == UKE_HANDOFF_OK && h.Count == 1u &&
          UkeHandoffFind(&h, UKE_HANDOFF_ROLE_DE_SYSTEM) == NULL);
    UkeHandoffWipe(&h, sizeof(h));
    CHECK(!h.Valid && h.Keys[0].Wrapped[99] == 0u);

    /* version 2: the writable ranges after the first page */
    handoff_page(page, 3u);
    put32(page + 4, UKE_HANDOFF_VERSION_WRITE | UKE_HANDOFF_HEADER << 16);
    CHECK(UkeHandoffParse(page, sizeof(page), &h) == UKE_HANDOFF_OK && h.WriteCount == 0u);
    put32(page + 52, UKE_HANDOFF_PAGE);
    put32(page + 56, 3u);
    CHECK(UkeHandoffParse(page, sizeof(page), &h) == UKE_HANDOFF_OK && h.Count == 3u &&
          h.WriteOffset == UKE_HANDOFF_PAGE && h.WriteCount == 3u);
    put32(page + 56, UKE_HANDOFF_WRITE_MAX);
    CHECK(UkeHandoffParse(page, sizeof(page), &h) == UKE_HANDOFF_OK);
    {
        uint32_t badw[][2] = {{UKE_HANDOFF_PAGE, UKE_HANDOFF_WRITE_MAX + 1u}, {UKE_HANDOFF_PAGE - 8u, 1u},
                              {UKE_HANDOFF_PAGE + 4u, 1u}, {UKE_HANDOFF_REGION, 1u}, {UKE_HANDOFF_REGION + 8u, 1u},
                              {UKE_HANDOFF_REGION - 8u, 2u}};
        for (unsigned i = 0u; i < sizeof(badw) / sizeof(badw[0]); ++i) {
            put32(page + 52, badw[i][0]);
            put32(page + 56, badw[i][1]);
            CHECK(UkeHandoffParse(page, sizeof(page), &h) == UKE_HANDOFF_EINVAL && !h.Valid && h.WriteCount == 0u);
        }
    }
    /* a version 1 page never has writable ranges, whatever the reserved bytes hold */
    put32(page + 4, UKE_HANDOFF_VERSION | UKE_HANDOFF_HEADER << 16);
    put32(page + 52, UKE_HANDOFF_PAGE);
    put32(page + 56, 3u);
    CHECK(UkeHandoffParse(page, sizeof(page), &h) == UKE_HANDOFF_OK && h.WriteCount == 0u);

    /* range checks and lookups */
    {
        static UKE_WRITE_LIST l;
        const UKE_WRITE_RANGE good[] = {{10u, 5u}, {15u, 1u}, {100u, 900u}};
        const UKE_WRITE_RANGE unsorted[] = {{100u, 5u}, {10u, 5u}};
        const UKE_WRITE_RANGE overlap[] = {{10u, 5u}, {14u, 5u}};
        const UKE_WRITE_RANGE empty[] = {{10u, 0u}};
        const UKE_WRITE_RANGE beyond[] = {{999u, 2u}};
        const UKE_WRITE_RANGE wrap[] = {{0xFFFFFFF0u, 0x20u}};
        CHECK(UkeWriteListCheck(good, 3u, 1000u) == UKE_HANDOFF_OK);
        CHECK(UkeWriteListCheck(good, 3u, 999u) == UKE_HANDOFF_EINVAL);
        CHECK(UkeWriteListCheck(unsorted, 2u, 1000u) == UKE_HANDOFF_EINVAL);
        CHECK(UkeWriteListCheck(overlap, 2u, 1000u) == UKE_HANDOFF_EINVAL);
        CHECK(UkeWriteListCheck(empty, 1u, 1000u) == UKE_HANDOFF_EINVAL);
        CHECK(UkeWriteListCheck(beyond, 1u, 1000u) == UKE_HANDOFF_EINVAL);
        CHECK(UkeWriteListCheck(wrap, 1u, 0x100000000ull) == UKE_HANDOFF_EINVAL);
        CHECK(UkeWriteListCheck(good, UKE_HANDOFF_WRITE_MAX + 1u, 1000u) == UKE_HANDOFF_EINVAL);
        CHECK(UkeWriteListCheck(NULL, 0u, 1000u) == UKE_HANDOFF_EINVAL);
        CHECK(UkeWriteListCheck(good, 0u, 1000u) == UKE_HANDOFF_OK);
        CHECK(!UkeWriteListContains(&l, 10u, 1u));          /* empty list */
        memcpy(l.Ranges, good, sizeof(good));
        l.Count = 3u;
        CHECK(UkeWriteListContains(&l, 10u, 5u) && UkeWriteListContains(&l, 14u, 1u) && UkeWriteListContains(&l, 15u, 1u));
        CHECK(UkeWriteListContains(&l, 100u, 900u) && UkeWriteListContains(&l, 999u, 1u));
        CHECK(!UkeWriteListContains(&l, 9u, 1u) && !UkeWriteListContains(&l, 9u, 2u));
        CHECK(!UkeWriteListContains(&l, 14u, 2u));          /* across two adjacent ranges: refused */
        CHECK(!UkeWriteListContains(&l, 16u, 1u) && !UkeWriteListContains(&l, 99u, 2u));
        CHECK(!UkeWriteListContains(&l, 999u, 2u) && !UkeWriteListContains(&l, 1000u, 1u));
        CHECK(!UkeWriteListContains(&l, 0u, 1u) && !UkeWriteListContains(&l, 12u, 0u));
        CHECK(!UkeWriteListContains(&l, UINT64_MAX - 1u, 2u) && !UkeWriteListContains(NULL, 10u, 1u));
        l.Count = UKE_HANDOFF_WRITE_MAX + 1u;
        CHECK(!UkeWriteListContains(&l, 10u, 1u));
    }
}

static uint64_t rd64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = v << 8 | p[i];
    return v;
}

static uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void test_vlun(void) {
    static uint8_t b[UKE_VLUN_BLOCK], e[4 * UKE_VLUN_BLOCK];
    uint8_t guid[16], cdb[16] = {0}, out[64];
    UKE_VLUN v;
    uint64_t real = 0;
    const uint64_t n = 1000u;

    for (int i = 0; i < 16; ++i) guid[i] = (uint8_t)(0x30 + i);
    CHECK(UkeVlunInit(&v, 6u, 6u, 100u, n, guid) == -1 && !v.Enabled);
    CHECK(UkeVlunInit(&v, 8u, 0u, 100u, n, guid) == -1);
    CHECK(UkeVlunInit(&v, 6u, 0u, 100u, 0u, guid) == -1);
    CHECK(UkeVlunInit(&v, 7u, 0u, 3518464u, n, guid) == 0 && v.Total == 256u + n + 5u && v.Lun == 7u);
    CHECK(memcmp(v.PartGuid, guid, 15) == 0 && v.PartGuid[15] != guid[15] && v.DiskGuid[15] != v.PartGuid[15]);

    /* protective MBR */
    UkeVlunSynthBlock(&v, 0u, b);
    CHECK(b[510] == 0x55u && b[511] == 0xAAu && b[446 + 4] == 0xEEu && rd32(b + 446 + 8) == 1u &&
          rd32(b + 446 + 12) == v.Total - 1u);
    /* primary header + entries, with CRCs */
    for (uint32_t i = 0u; i < 4u; ++i) UkeVlunSynthBlock(&v, 2u + i, e + i * UKE_VLUN_BLOCK);
    UkeVlunSynthBlock(&v, 1u, b);
    CHECK(memcmp(b, "EFI PART", 8) == 0 && rd32(b + 12) == 92u && rd64(b + 24) == 1u && rd64(b + 32) == v.Total - 1u);
    CHECK(rd64(b + 40) == 6u && rd64(b + 48) == 256u + n - 1u && rd64(b + 72) == 2u && rd32(b + 80) == 128u);
    CHECK(rd32(b + 88) == UkeVlunCrc32(e, sizeof(e)));
    {
        uint32_t crc = rd32(b + 16);
        memset(b + 16, 0, 4);
        CHECK(crc == UkeVlunCrc32(b, 92u));
    }
    CHECK(rd64(e + 32) == 256u && rd64(e + 40) == 256u + n - 1u && e[0] == 0xA2u && e[3] == 0xEBu &&
          rd64(e + 48) == 0x1000000000000000ull && e[56] == 'u' && e[57] == 0 && e[128] == 0u);
    CHECK(memcmp(e + 16, v.PartGuid, 16) == 0);
    /* backup entries and header */
    {
        static uint8_t e2[4 * UKE_VLUN_BLOCK];
        for (uint32_t i = 0u; i < 4u; ++i) UkeVlunSynthBlock(&v, 256u + n + i, e2 + i * UKE_VLUN_BLOCK);
        CHECK(memcmp(e, e2, sizeof(e)) == 0);
        UkeVlunSynthBlock(&v, v.Total - 1u, b);
        CHECK(rd64(b + 24) == v.Total - 1u && rd64(b + 32) == 1u && rd64(b + 72) == 256u + n &&
              rd32(b + 88) == UkeVlunCrc32(e, sizeof(e)));
    }
    UkeVlunSynthBlock(&v, 6u, b);
    CHECK(b[0] == 0u && b[4095] == 0u);

    /* mapping */
    CHECK(UkeVlunMap(&v, 0u, 256u, &real) == UKE_VLUN_SYNTH);
    CHECK(UkeVlunMap(&v, 256u, 1000u, &real) == UKE_VLUN_MAPPED && real == 3518464u);
    CHECK(UkeVlunMap(&v, 1255u, 1u, &real) == UKE_VLUN_MAPPED && real == 3518464u + 999u);
    CHECK(UkeVlunMap(&v, 255u, 2u, &real) == UKE_VLUN_EINVAL);
    CHECK(UkeVlunMap(&v, 1255u, 2u, &real) == UKE_VLUN_EINVAL);
    CHECK(UkeVlunMap(&v, 1256u, 5u, &real) == UKE_VLUN_SYNTH);
    CHECK(UkeVlunMap(&v, 1256u, 6u, &real) == UKE_VLUN_EINVAL);
    CHECK(UkeVlunMap(&v, 0u, 0u, &real) == UKE_VLUN_EINVAL);
    CHECK(UkeVlunMap(&v, UINT64_MAX, 2u, &real) == UKE_VLUN_EINVAL);
    UkeVlunReadCdb(0x0102030405060708ull, 0x11223344u, cdb);
    CHECK(cdb[0] == 0x88u && cdb[2] == 1u && cdb[9] == 8u && cdb[10] == 0x11u && cdb[13] == 0x44u && cdb[1] == 0u);

    /* emulated commands */
    memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x12u;
    CHECK(UkeVlunInquiry(&v, cdb, out, 64u) == 36 && out[0] == 0u && memcmp(out + 16, "Android userdata", 16) == 0);
    CHECK(UkeVlunInquiry(&v, cdb, out, 5u) == 5);
    cdb[1] = 1u; cdb[2] = 0x00u;
    CHECK(UkeVlunInquiry(&v, cdb, out, 64u) == 7 && out[3] == 3u && out[6] == 0x83u);
    cdb[2] = 0x80u;
    CHECK(UkeVlunInquiry(&v, cdb, out, 64u) == 36 && out[3] == 32u && out[4] == '3' && out[5] == '0');
    cdb[2] = 0x83u;
    CHECK(UkeVlunInquiry(&v, cdb, out, 64u) == 48 && out[3] == 44u && out[5] == 1u && out[7] == 40u);
    cdb[2] = 0xB0u;
    CHECK(UkeVlunInquiry(&v, cdb, out, 64u) == -1);
    cdb[1] = 0u; cdb[2] = 0x80u;
    CHECK(UkeVlunInquiry(&v, cdb, out, 64u) == -1);
    CHECK(UkeVlunReadCapacity10(&v, out, 64u) == 8 && out[2] == 0x04u && out[3] == 0xECu && out[6] == 0x10u);
    CHECK(UkeVlunReadCapacity16(&v, out, 64u) == 32 && out[6] == 0x04u && out[7] == 0xECu && out[10] == 0x10u);
    cdb[0] = 0x1Au;
    CHECK(UkeVlunModeSense(cdb, 0, out, 64u) == 4 && out[0] == 3u && out[2] == 0x80u);
    CHECK(UkeVlunModeSense(cdb, 1, out, 64u) == 4 && out[0] == 3u && out[2] == 0u);
    cdb[0] = 0x5Au;
    CHECK(UkeVlunModeSense(cdb, 0, out, 64u) == 8 && out[1] == 6u && out[3] == 0x80u);
    CHECK(UkeVlunModeSense(cdb, 1, out, 64u) == 8 && out[1] == 6u && out[3] == 0u);

    /* writes: WRITE(10/16) inside userdata and one range only */
    {
        static UKE_WRITE_LIST wl;
        static uint8_t page[UKE_VLUN_WRITABLE_HEADER + 16u];
        UKE_VLUN_WRITE_STATS st = {3u, 2u, 77u};
        uint8_t w[16];
        uint32_t nb = 0u;
        wl.Count = 2u;
        wl.Ranges[0] = (UKE_WRITE_RANGE){10u, 20u};
        wl.Ranges[1] = (UKE_WRITE_RANGE){500u, 500u};
        memset(w, 0, sizeof(w));
        w[0] = 0x2Au; w[5] = (uint8_t)(256u + 10u); w[4] = (uint8_t)((256u + 10u) >> 8); w[8] = 20u;
        real = 0u;
        CHECK(UkeVlunCheckWrite(&v, &wl, w, 10u, 20u * 4096u, &real, &nb) == 1 && real == 3518464u + 10u && nb == 20u);
        CHECK(!UkeVlunCheckWrite(&v, &wl, w, 10u, 19u * 4096u, &real, &nb));   /* transfer does not match */
        CHECK(!UkeVlunCheckWrite(&v, &wl, w, 9u, 20u * 4096u, &real, &nb));    /* short CDB */
        CHECK(!UkeVlunCheckWrite(&v, NULL, w, 10u, 20u * 4096u, &real, &nb));
        w[8] = 21u;
        CHECK(!UkeVlunCheckWrite(&v, &wl, w, 10u, 21u * 4096u, &real, &nb));   /* one block past the range */
        w[8] = 0u;
        CHECK(!UkeVlunCheckWrite(&v, &wl, w, 10u, 0u, &real, &nb));
        memset(w, 0, sizeof(w));
        w[0] = 0x8Au; w[1] = 0x08u; w[8] = (uint8_t)((256u + 500u) >> 8); w[9] = (uint8_t)(256u + 500u); w[13] = 200u;
        CHECK(UkeVlunCheckWrite(&v, &wl, w, 16u, 200u * 4096u, &real, &nb) == 1 && real == 3518464u + 500u);
        w[9] = (uint8_t)(256u + 499u);
        CHECK(!UkeVlunCheckWrite(&v, &wl, w, 16u, 200u * 4096u, &real, &nb));  /* one block before */
        w[8] = 0u; w[9] = 2u;
        CHECK(!UkeVlunCheckWrite(&v, &wl, w, 16u, 200u * 4096u, &real, &nb));  /* the GPT */
        w[0] = 0x93u;                                                          /* WRITE SAME(16) */
        CHECK(!UkeVlunCheckWrite(&v, &wl, w, 16u, 4096u, &real, &nb));
        w[0] = 0xAAu;                                                          /* WRITE(12): not used */
        CHECK(!UkeVlunCheckWrite(&v, &wl, w, 16u, 4096u, &real, &nb));
        UkeVlunWriteCdb(0x123456789ull, 8u, 1, w);
        CHECK(w[0] == 0x8Au && w[1] == 0x08u && w[5] == 0x01u && w[9] == 0x89u && w[13] == 8u);
        UkeVlunWriteCdb(5u, 1u, 0, w);
        CHECK(w[1] == 0u && w[9] == 5u);
        CHECK(UkeVlunWritablePage(&wl, &st, page, sizeof(page)) == (int)sizeof(page));
        CHECK(page[1] == 0xC2u && page[3] == UKE_VLUN_WRITABLE_HEADER + 16u - 4u && page[7] == 2u &&
              page[11] == 3u && page[15] == 2u && page[23] == 77u && page[30] == 1u && page[31] == 0u);
        CHECK(page[35] == 10u && page[39] == 20u && page[42] == 0x01u && page[43] == 0xF4u && page[47] == 0xF4u);
        CHECK(UkeVlunWritablePage(&wl, &st, page, 36u) == 32);                 /* whole ranges only */
        CHECK(UkeVlunWritablePage(NULL, NULL, page, sizeof(page)) == 32 && page[7] == 0u && page[16] == 0xFFu);
    }

    /* REPORT LUNS from a device with LUN 0..5 and a W-LUN */
    {
        uint8_t r[80] = {0};
        r[3] = 56u;
        for (int i = 0; i < 6; ++i) r[8 + 8 * i + 1] = (uint8_t)i;
        r[56] = 0xC1u; r[57] = 0x50u;
        CHECK(UkeVlunPatchReportLuns(7u, r, 64u, 80u) == 72 && r[3] == 64u && r[64] == 0u && r[65] == 7u);
        CHECK(UkeVlunPatchReportLuns(7u, r, 72u, 80u) == -1);
        r[3] = 56u;
        CHECK(UkeVlunPatchReportLuns(7u, r, 64u, 64u) == 64 && r[3] == 64u);   /* no room: counted, retried larger */
        r[3] = 56u;
        CHECK(UkeVlunPatchReportLuns(7u, r, 16u, 16u) == 16 && r[3] == 64u);   /* header-sized first request */
        r[3] = 56u;
        CHECK(UkeVlunPatchReportLuns(7u, r, 40u, 80u) == 40 && r[3] == 64u);   /* truncated list */
        r[3] = 57u;
        CHECK(UkeVlunPatchReportLuns(7u, r, 64u, 80u) == 64 && r[3] == 57u);   /* malformed: untouched */
    }

    /* FBE key page and vendor read */
    {
        UKE_VLUN_FBE_KEY k[2];
        UKE_VLUN_FBE_READ fr;
        uint8_t page[256], c[16] = {0xC1u, 1u, 0, 0, 0x03u, 0xE7u, 0x11u, 0, 0, 0, 0, 0, 0, 5u, 0, 1u};
        memset(k, 0, sizeof(k));
        k[0].Role = 2u; k[1].Role = 3u; k[1].KeyId[0] = 0xAAu; k[1].Secret[31] = 0x55u;
        CHECK(UkeVlunKeysPage(k, 2u, page, sizeof(page)) == 112 && page[1] == 0xC0u && page[3] == 108u && page[4] == 2u);
        CHECK(page[8] == 2u && page[9] == 0u && page[60] == 3u && page[61] == 1u && page[64] == 0xAAu && page[111] == 0x55u);
        CHECK(UkeVlunKeysPage(k, 5u, page, sizeof(page)) == -1 && UkeVlunKeysPage(k, 0u, page, sizeof(page)) == 8);
        CHECK(UkeVlunKeysPage(k, 2u, page, 10u) == 10);
        CHECK(UkeVlunParseFbeRead(&v, c, 16u, &fr) == 0 && fr.KeyIndex == 1u && fr.Block == 999u && fr.Blocks == 1u &&
              fr.Dun == 0x1100000000000005ull);
        CHECK(UkeVlunParseFbeRead(&v, c, 10u, &fr) == -1);
        c[15] = 2u;
        CHECK(UkeVlunParseFbeRead(&v, c, 16u, &fr) == -1);                  /* 999 + 2 > 1000 blocks */
        c[15] = 0u;
        CHECK(UkeVlunParseFbeRead(&v, c, 16u, &fr) == -1);
        c[15] = 1u; c[1] = 4u;
        CHECK(UkeVlunParseFbeRead(&v, c, 16u, &fr) == -1);
        c[1] = 0u; c[0] = 0x88u;
        CHECK(UkeVlunParseFbeRead(&v, c, 16u, &fr) == -1);
    }

    /* image for an independent check: UKE_VLUN_IMAGE=path writes the synthesized blocks (sparse) */
    if (getenv("UKE_VLUN_IMAGE")) {
        FILE* f = fopen(getenv("UKE_VLUN_IMAGE"), "wb");
        for (uint64_t lba = 0u; f && lba < v.Total; ++lba) {
            if (lba >= 6u && lba < 256u + n) continue;
            UkeVlunSynthBlock(&v, lba, b);
            fseek(f, (long)(lba * UKE_VLUN_BLOCK), SEEK_SET);
            fwrite(b, 1, UKE_VLUN_BLOCK, f);
        }
        if (f) fclose(f);
    }
}

int main(void) {
    UKE_UFS_UCD_SLOT slot;
    UKE_UFSHCI_UTRD utrd;
    UKE_UFS_DECODED_RESULT decoded;

    CHECK(Sm8750Supported(0x400u, 0x60010000u, UFS_CAP_MCQ | 31u));
    CHECK(!Sm8750Supported(0x400u, 0x60010000u, UFS_CAP_LEGACY_REMOVED | 31u));
    CHECK(!Sm8750Supported(0x400u, 0x60010000u, 15u));
    CHECK(!Sm8750Supported(0x400u, 0x50010000u, 31u));
    CHECK(!Sm8750Supported(0x310u, 0x60010000u, 31u));
    CHECK(Sm8750CoreClock(0xFFFFFFFFu) == 0xF193FEFFu);
    CHECK(Sm8750Gear(5, 0x50, 5, 5) == 5);
    CHECK(Sm8750Gear(5, 0x50, 5, 4) == 4);
    CHECK(Sm8750Gear(5, 0x40, 5, 5) == 4);
    CHECK(Sm8750Gear(5, 0x50, 3, 5) == 3);
    CHECK(Sm8750Gear(5, 0, 5, 5) == 3);
    CHECK(Sm8750Gear(5, 0x50, 0, 5) == 0);
    CHECK(Sm8750Lanes(2, 2, 2) == 2);
    CHECK(Sm8750Lanes(2, 1, 2) == 1);
    CHECK(Sm8750Lanes(2, 2, 0) == 0);
    test_handoff();
    test_vlun();

    /* 1. Verify JESD223 structure sizes and slot geometry */
    CHECK(sizeof(UKE_UFSHCI_UTRD) == 32u);
    CHECK(sizeof(UKE_UFSHCI_PRDT_ENTRY) == 16u);
    CHECK(sizeof(UKE_UFSHCI_UTMRD) == 80u);
    CHECK(sizeof(UKE_UFSHCI_COMMAND_UPIU) == 32u);
    CHECK(sizeof(UKE_UFSHCI_RESPONSE_UPIU) == 52u);
    CHECK(sizeof(UKE_UFSHCI_QUERY_UPIU) == 32u);
    CHECK(sizeof(UKE_UFSHCI_NOP_UPIU) == 32u);
    CHECK(sizeof(UKE_UFS_UCD_SLOT) == 4096u);
    CHECK(offsetof(UKE_UFS_UCD_SLOT, RespBytes) == 0x80u);
    CHECK(offsetof(UKE_UFS_UCD_SLOT, Prdt) == 0x100u);

    /* 2. NOP OUT encoding */
    UkeUfsEncodeNopOut(&slot, 0x17u);
    CHECK(slot.ReqBytes[0] == UFS_UPIU_TX_NOP_OUT);
    CHECK(slot.ReqBytes[3] == 0x17u);

    /* 3. Query Write Flag (fDeviceInit = 0x01) */
    UkeUfsEncodeQueryFlag(&slot, 0x05u, 1u, UFS_QUERY_OP_SET_FLAG, UFS_QUERY_FLAG_DEVICE_INIT);
    CHECK(slot.ReqBytes[0] == UFS_UPIU_TX_QUERY_REQ);
    CHECK(slot.ReqBytes[3] == 0x05u);
    CHECK(slot.ReqBytes[5] == UFS_QUERY_FUNC_STD_WRITE);
    CHECK(slot.ReqBytes[12] == UFS_QUERY_OP_SET_FLAG);
    CHECK(slot.ReqBytes[13] == UFS_QUERY_FLAG_DEVICE_INIT);

    /* 4. SCSI READ(10) 256 KiB command + multi-fragment PRDT + UTRD encoding */
    {
        uint8_t cdb[10] = { 0x28u, 0x00u, 0x00u, 0x01u, 0x02u, 0x03u, 0x00u, 0x00u, 0x40u, 0x00u };
        UKE_UFS_SG_FRAGMENT frags[2] = {
            { 0x0000000180001000ull, 0x40000u },
            { 0x0000000280005000ull, 0x40000u }
        };
        uint32_t totalBytes = 0u;
        uint16_t prdtN;
        const UKE_UFSHCI_COMMAND_UPIU* cmd = (const UKE_UFSHCI_COMMAND_UPIU*)slot.ReqBytes;

        UkeUfsEncodeCommand(&slot, 0x03u, 0x00u, UFS_TRD_DD_READ, 0x80000u, cdb, sizeof(cdb));
        CHECK(cmd->Hdr.TransType == UFS_UPIU_TX_COMMAND);
        CHECK(cmd->Hdr.Flags == UFS_UPIU_CMD_FLAG_READ);
        CHECK(cmd->Hdr.Lun == 0x00u);
        CHECK(cmd->Hdr.TaskTag == 0x03u);
        CHECK(cmd->ExpDataTranLenBe == UkeSwap32(0x80000u));
        CHECK(memcmp(cmd->Cdb, cdb, 10u) == 0);
        CHECK(cmd->Cdb[10] == 0u);

        prdtN = UkeUfsEncodePrdtFromFragments(slot.Prdt, UFS_MAX_PRDT_ENTRIES, frags, 2u, &totalBytes);
        CHECK(prdtN == 2u);
        CHECK(totalBytes == 0x80000u);
        CHECK(slot.Prdt[0].DbAddr == 0x80001000u);
        CHECK(slot.Prdt[0].DbAddrU == 0x00000001u);
        CHECK(slot.Prdt[0].DbCount == 0x3FFFFu);
        CHECK(slot.Prdt[1].DbAddr == 0x80005000u);
        CHECK(slot.Prdt[1].DbAddrU == 0x00000002u);

        /* Splitting >256 KiB single fragment automatically across multiple PRDTs */
        {
            UKE_UFS_SG_FRAGMENT bigFrag = { 0x0000000090000000ull, 0x80000u };
            uint32_t splitTotal = 0u;
            uint16_t splitN = UkeUfsEncodePrdtFromFragments(slot.Prdt, UFS_MAX_PRDT_ENTRIES, &bigFrag, 1u, &splitTotal);
            CHECK(splitN == 2u);
            CHECK(splitTotal == 0x80000u);
            CHECK(slot.Prdt[0].DbAddr == 0x90000000u && slot.Prdt[0].DbCount == 0x3FFFFu);
            CHECK(slot.Prdt[1].DbAddr == 0x90040000u && slot.Prdt[1].DbCount == 0x3FFFFu);
        }

        /* Unaligned fragment rejection */
        {
            UKE_UFS_SG_FRAGMENT badFrag = { 0x90000002ull, 64u };
            CHECK(UkeUfsEncodePrdtFromFragments(slot.Prdt, UFS_MAX_PRDT_ENTRIES, &badFrag, 1u, NULL) == 0u);
        }

        UkeUfsEncodeUtrd(&utrd, 0x00000001A0002000ull, UFS_TRD_DD_READ,
                         UFS_UCD_RESP_OFFSET_BYTES, UFS_UCD_RESP_MAX_BYTES,
                         UFS_UCD_PRDT_OFFSET_BYTES, prdtN);
        CHECK(utrd.Dw0 == ((1u << 28) | (2u << 25) | (1u << 24)));
        CHECK((utrd.Dw2 & 0xFFu) == UFS_TRD_OCS_INIT);
        CHECK(utrd.UcdBa == 0xA0002000u);
        CHECK(utrd.UcdBaU == 0x00000001u);
        CHECK(utrd.RuO == 32u);
        CHECK(utrd.RuL == 32u);
        CHECK(utrd.PrdtO == 64u);
        CHECK(utrd.PrdtL == 2u);
    }

    /* 5. Response UPIU + Sense decoding + Write-Protect guard */
    {
        UKE_UFSHCI_RESPONSE_UPIU* resp = (UKE_UFSHCI_RESPONSE_UPIU*)slot.RespBytes;
        memset(resp, 0, sizeof(*resp));
        utrd.Dw2 = UFS_TRD_OCS_SUCCESS;
        resp->Hdr.TransType = UFS_UPIU_TX_RESPONSE;
        resp->Hdr.Response = 0x01u; /* TARGET FAILURE */
        resp->Hdr.Status = 0x02u;   /* CHECK CONDITION */
        resp->ResidualTranCountBe = UkeSwap32(512u);
        resp->SenseDataLenBe = UkeSwap16(18u);
        resp->SenseData[0] = 0x70u;
        resp->SenseData[2] = 0x05u; /* ILLEGAL REQUEST */
        resp->SenseData[12] = 0x20u;

        UkeUfsDecodeResponse(&utrd, &slot, &decoded);
        CHECK(decoded.Ocs == 0u);
        CHECK(decoded.UpiuTransType == UFS_UPIU_TX_RESPONSE);
        CHECK(decoded.UpiuFlags == 0u);
        CHECK(decoded.UpiuResponse == 0x01u);
        CHECK(decoded.ScsiStatus == 0x02u);
        CHECK(decoded.ResidualCount == 0u); /* Ignored unless UNDERFLOW/OVERFLOW flag set */
        CHECK(decoded.SenseLength == 18u);
        CHECK(decoded.SenseData[0] == 0x70u && decoded.SenseData[2] == 0x05u && decoded.SenseData[12] == 0x20u);

        resp->Hdr.Flags = UFS_UPIU_RSP_FLAG_UNDERFLOW;
        UkeUfsDecodeResponse(&utrd, &slot, &decoded);
        CHECK(decoded.UpiuFlags == UFS_UPIU_RSP_FLAG_UNDERFLOW);
        CHECK(decoded.ResidualCount == 512u);

        resp->Hdr.Flags = UFS_UPIU_RSP_FLAG_OVERFLOW;
        UkeUfsDecodeResponse(&utrd, &slot, &decoded);
        CHECK(decoded.UpiuFlags == UFS_UPIU_RSP_FLAG_OVERFLOW);
        CHECK(decoded.ResidualCount == 512u);

        CHECK(UkeUfsIsWriteCommand(0x2Au) == 1);
        CHECK(UkeUfsIsWriteCommand(0x8Au) == 1);
        CHECK(UkeUfsIsWriteCommand(0x35u) == 1);
        CHECK(UkeUfsIsWriteCommand(0x41u) == 1);
        CHECK(UkeUfsIsWriteCommand(0x93u) == 1);
        CHECK(UkeUfsIsWriteCommand(0x15u) == 1);
        CHECK(UkeUfsIsWriteCommand(0x3Fu) == 1);
        CHECK(UkeUfsIsWriteCommand(0x48u) == 1);
        CHECK(UkeUfsIsWriteCommand(0x55u) == 1);
        CHECK(UkeUfsIsWriteCommand(0x83u) == 1);
        CHECK(UkeUfsIsWriteCommand(0x89u) == 1);
        CHECK(UkeUfsIsWriteCommand(0x8Bu) == 1);
        CHECK(UkeUfsIsWriteCommand(0x9Au) == 1);
        CHECK(UkeUfsIsWriteCommand(0x9Fu) == 1);
        CHECK(UkeUfsIsWriteCommand(0x28u) == 0);
        CHECK(UkeUfsIsWriteCommand(0x12u) == 0);
        CHECK(UkeUfsIsWriteCommand(0xA0u) == 0);

        /* 6. Pad 7's verified 4 KiB LUN 0 write window. */
        {
            const uint64_t s = UFS_UKE_WINDOWS_FIRST;
            const uint64_t e = UFS_UKE_WINDOWS_LAST;
            uint8_t w10_ok[10] = { 0x2Au, 0u, 0x02u, 0x14u, 0x77u, 0x00u, 0u, 0u, 1u, 0u };
            uint8_t w10_end[10] = { 0x2Au, 0u, 0x03u, 0xB1u, 0x47u, 0xFBu, 0u, 0u, 1u, 0u };
            uint8_t w10_edge[10] = { 0x2Au, 0u, 0x03u, 0xB1u, 0x47u, 0xFAu, 0u, 0u, 1u, 0u };
            uint8_t w10_cross[10] = { 0x2Au, 0u, 0x03u, 0xB1u, 0x47u, 0xFAu, 0u, 0u, 2u, 0u };
            uint8_t w10_pre[10] = { 0x2Au, 0u, 0x01u, 0xEFu, 0x3Au, 0xFFu, 0u, 0u, 2u, 0u };
            uint8_t w10_android[10] = {0x2Au, 0u, 0u, 0u, 0x10u, 0x03u, 0u, 0u, 1u, 0u};
            uint8_t w10_gpt[10]   = { 0x2Au, 0, 0x00u, 0x00u, 0x00u, 0x01u, 0, 0x00u, 0x01u, 0 }; /* GPT LBA 1 */
            uint8_t w16_ovf[16]   = { 0x8Au, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 2, 0, 0 };
            uint8_t unmap6[6]     = { 0x42u, 0, 0, 0, 0, 0 };
            uint8_t r10_gpt[10]   = { 0x28u, 0, 0, 0, 0, 1, 0, 0, 1, 0 };

            CHECK(UkeUfsIsWriteAllowed(1u, 0u, w10_ok, sizeof(w10_ok), 0u, s, e) == 0);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w10_ok, sizeof(w10_ok), 0u, s, e) == 1);
            CHECK(UkeUfsIsWriteAllowed(0u, 1u, w10_ok, sizeof(w10_ok), 0u, s, e) == 0);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w10_edge, sizeof(w10_edge), 0u, s, e) == 1);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w10_end, sizeof(w10_end), 0u, s, e) == 0);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w10_cross, sizeof(w10_cross), 0u, s, e) == 0);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w10_pre, sizeof(w10_pre), 0u, s, e) == 0);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w10_gpt, sizeof(w10_gpt), 0u, s, e) == 0);
            CHECK(!UkeUfsIsWriteAllowed(0u, 0u, w10_android, sizeof(w10_android), 0u, s, e));
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w16_ovf, sizeof(w16_ovf), 0u, s, e) == 0);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, unmap6, sizeof(unmap6), 0u, s, e) == 0);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, r10_gpt, sizeof(r10_gpt), 0u, s, e) == 1);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w10_gpt, sizeof(w10_gpt), 0u, 0u, 0u) == 0);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w10_ok, sizeof(w10_ok), 0u, e, s) == 0);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w10_ok, sizeof(w10_ok), 0u, s, s) == 0);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w10_ok, sizeof(w10_ok), 0u, s - 1u, e) == 0);
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w10_ok, sizeof(w10_ok), 0u, s, e + 1u) == 0);
            CHECK(UkeUfsValidateWriteTransfer(w10_ok, sizeof(w10_ok), 4096u, UFS_TRD_DD_WRITE));
            CHECK(!UkeUfsValidateWriteTransfer(w10_ok, sizeof(w10_ok), 512u, UFS_TRD_DD_WRITE));
            CHECK(!UkeUfsValidateWriteTransfer(w10_ok, sizeof(w10_ok), 4096u, UFS_TRD_DD_READ));
            {
                uint8_t w16[16] = {0x8Au, 0u, 0u, 0u, 0u, 0u, w10_ok[2], w10_ok[3],
                                   w10_ok[4], w10_ok[5], 0u, 0u, 0u, 16u, 0u, 0u};
                const UKE_UFSHCI_COMMAND_UPIU* cmd = (const UKE_UFSHCI_COMMAND_UPIU*)slot.ReqBytes;
                CHECK(UkeUfsIsWriteAllowed(0u, 0u, w16, sizeof(w16), 0u, s, e));
                CHECK(UkeUfsValidateWriteTransfer(w16, sizeof(w16), UFS_DUMP_MAX_XFER_BYTES, UFS_TRD_DD_WRITE));
                UkeUfsEncodeCommand(&slot, 0u, 0u, UFS_TRD_DD_WRITE, UFS_DUMP_MAX_XFER_BYTES, w16, sizeof(w16));
                CHECK(cmd->Hdr.Flags == UFS_UPIU_CMD_FLAG_WRITE);
                CHECK(UkeSwap32(cmd->ExpDataTranLenBe) == UFS_DUMP_MAX_XFER_BYTES);
                CHECK(memcmp(cmd->Cdb, w16, sizeof(w16)) == 0);
            }
        }
    }

    /* 7. Microsoft boot-drive / dump-mode compliance checks */
    {
        CHECK(UFS_DUMP_UNCACHED_POOL_BYTES <= 32768u);
        CHECK(UFS_DUMP_UNCACHED_POOL_BYTES == 28672u);
        CHECK(UFS_DUMP_MAX_SCSI_SLOTS == 1u);
        CHECK(UFS_DUMP_INTERNAL_SLOT == 0u);
        CHECK(UFS_DUMP_MAX_XFER_BYTES == 65536u);
        CHECK(UFS_DUMP_BOUNCE_BYTES == 16384u);
        CHECK(UFS_DUMP_MAX_PRDT_BREAKS == 16u);
        CHECK(UFS_DUMP_MAX_PRDT_ENTRIES == 17u);

        CHECK(UkeUfsParseDumpArgumentString(NULL) == 0u);
        CHECK(UkeUfsParseDumpArgumentString("") == 0u);
        CHECK(UkeUfsParseDumpArgumentString("dump=0") == 0u);
        CHECK(UkeUfsParseDumpArgumentString("foo=bar;baz=1") == 0u);
        CHECK(UkeUfsParseDumpArgumentString("dump=1") == 1u);
        CHECK(UkeUfsParseDumpArgumentString("DUMP=1") == 1u);
        CHECK(UkeUfsParseDumpArgumentString("foo=0; dump=1; bar=2") == 1u);
        CHECK(UkeUfsParseDumpArgumentString("dump=2") == 2u);
        CHECK(UkeUfsParseDumpArgumentString("hiber=1") == 2u);
        CHECK(UkeUfsParseDumpArgumentString("HIBER=1") == 2u);
        CHECK(UkeUfsParseDumpArgumentString("markdump=1") == 3u);
        CHECK(UkeUfsParseDumpArgumentString("dump=3") == 3u);
        CHECK(UkeUfsParseDumpArgumentString("dump=4") == 4u);
        CHECK(UkeUfsParseDumpArgumentString("notdump=1") == 0u);

        {
            UKE_UFS_DUMP_PRIVATE_DATA published = {0};
            UKE_UFS_CONFIG config = {0};
            config.ReadOnlyMode = 1u;
            published.Magic = UKE_UFS_DUMP_DATA_MAGIC;
            published.Size = sizeof(published);
            published.Version = UKE_UFS_DUMP_DATA_VERSION;
            published.Config.WriteAllowStartLba = (uint32_t)UFS_UKE_WINDOWS_FIRST;
            published.Config.WriteAllowEndLba = (uint32_t)UFS_UKE_WINDOWS_LAST;

            CHECK(!UkeUfsCopyDumpConfig(NULL, &config));
            CHECK(config.ReadOnlyMode == 1u);
            --published.Size;
            CHECK(!UkeUfsCopyDumpConfig(&published, &config));
            ++published.Size;
            --published.Version;
            CHECK(!UkeUfsCopyDumpConfig(&published, &config));
            ++published.Version;
            published.Magic = 0u;
            CHECK(!UkeUfsCopyDumpConfig(&published, &config));
            published.Magic = UKE_UFS_DUMP_DATA_MAGIC;
            CHECK(UkeUfsCopyDumpConfig(&published, &config));
            CHECK(UkeUfsWriteWindowValid(config.ReadOnlyMode, config.WriteAllowLun,
                                         config.WriteAllowStartLba, config.WriteAllowEndLba));
            published.Config.WriteAllowEndLba = 0u;
            CHECK(config.WriteAllowEndLba == UFS_UKE_WINDOWS_LAST);
        }

        /* DiskDump submits one 64 KiB MDL, potentially spanning 17 DMA ranges. */
        {
            UKE_UFS_SG_FRAGMENT frags[UFS_DUMP_MAX_PRDT_ENTRIES];
            uint32_t totalBytes = 0u;
            for (uint32_t i = 0u; i < UFS_DUMP_MAX_PRDT_ENTRIES; ++i) {
                frags[i].PhysAddr = 0x180000000ull + i * 8192u;
                frags[i].Length = 4096u;
            }
            frags[0].PhysAddr += 16u;
            frags[0].Length -= 16u;
            frags[UFS_DUMP_MAX_PRDT_ENTRIES - 1u].Length = 16u;
            CHECK(UkeUfsEncodePrdtFromFragments(slot.Prdt, UFS_DUMP_MAX_PRDT_ENTRIES, frags,
                                               UFS_DUMP_MAX_PRDT_ENTRIES, &totalBytes) == 17u);
            CHECK(totalBytes == UFS_DUMP_MAX_XFER_BYTES);
            CHECK(slot.Prdt[0].DbAddrU == 1u && slot.Prdt[16].DbCount == 15u);
            CHECK(UkeUfsEncodePrdtFromFragments(slot.Prdt, 16u, frags, 17u, NULL) == 0u);
            frags[0].PhysAddr += 2u;
            CHECK(UkeUfsEncodePrdtFromFragments(slot.Prdt, 17u, frags, 17u, NULL) == 0u);
        }

        /* Missing or unusable SG can use four 16 KiB commands on verified 4 KiB LUN 0. */
        {
            uint8_t w10[] = {0x2Au, 0x18u, 0x01u, 0xEFu, 0x3Bu, 0x00u, 3u, 0u, 16u, 0u};
            uint8_t rw16[] = {0x88u, 0x08u, 0u, 0u, 0u, 0u, 1u, 0xEFu, 0x3Bu, 0xFCu, 0u, 0u, 0u, 5u, 0u, 0u};
            uint8_t chunk[16];
            CHECK(UkeUfsIsWriteAllowed(0u, 0u, w10, sizeof(w10), 0u,
                                       UFS_UKE_WINDOWS_FIRST, UFS_UKE_WINDOWS_LAST));
            for (uint32_t i = 0u; i < 4u; ++i) {
                CHECK(UkeUfsBuildDumpRwChunk(w10, sizeof(w10), 65536u, i * 16384u,
                                             UFS_TRD_DD_WRITE, chunk) == 16384u);
                CHECK(chunk[5] == i * 4u && chunk[8] == 4u && chunk[1] == 0x18u && chunk[6] == 3u);
                CHECK(UkeUfsIsWriteAllowed(0u, 0u, chunk, sizeof(w10), 0u,
                                           UFS_UKE_WINDOWS_FIRST, UFS_UKE_WINDOWS_LAST));
                CHECK(UkeUfsValidateWriteTransfer(chunk, sizeof(w10), 16384u, UFS_TRD_DD_WRITE));
            }
            CHECK(UkeUfsBuildDumpRwChunk(rw16, sizeof(rw16), 20480u, 16384u,
                                         UFS_TRD_DD_READ, chunk) == 4096u);
            CHECK(chunk[8] == 0x3Cu && chunk[9] == 0u && chunk[13] == 1u && chunk[1] == 0x08u);
            CHECK(UkeUfsBuildDumpRwChunk(w10, sizeof(w10), 65536u, 2u, UFS_TRD_DD_WRITE, chunk) == 0u);
            CHECK(UkeUfsBuildDumpRwChunk(w10, sizeof(w10), 65532u, 0u, UFS_TRD_DD_WRITE, chunk) == 0u);
            CHECK(UkeUfsBuildDumpRwChunk(w10, sizeof(w10), 65536u, 0u, UFS_TRD_DD_READ, chunk) == 0u);
            w10[4] = 0x3Au;
            w10[5] = 0xFFu;
            CHECK(!UkeUfsIsWriteAllowed(0u, 0u, w10, sizeof(w10), 0u,
                                        UFS_UKE_WINDOWS_FIRST, UFS_UKE_WINDOWS_LAST));
            memset(w10 + 2, 0xFF, 4u);
            CHECK(UkeUfsBuildDumpRwChunk(w10, sizeof(w10), 65536u, 0u, UFS_TRD_DD_WRITE, chunk) == 0u);
        }

        /* Direct streaming PRDT append without stack fragment array */
        {
            uint16_t cnt = 0u;
            cnt = UkeUfsAppendPrdtSegment(slot.Prdt, UFS_DUMP_MAX_PRDT_ENTRIES, cnt, 0x0000000180000000ull, 0x1000u);
            CHECK(cnt == 1u);
            cnt = UkeUfsAppendPrdtSegment(slot.Prdt, UFS_DUMP_MAX_PRDT_ENTRIES, cnt, 0x0000000180004000ull, 0x2000u);
            CHECK(cnt == 2u);
            CHECK(slot.Prdt[0].DbAddr == 0x80000000u && slot.Prdt[0].DbCount == 0x0FFFu);
            CHECK(slot.Prdt[1].DbAddr == 0x80004000u && slot.Prdt[1].DbCount == 0x1FFFu);
            CHECK(UkeUfsAppendPrdtSegment(slot.Prdt, 2u, cnt, 0x80008000ull, 0x1000u) == 0u);
        }
    }

    /* 8. UNMAP descriptor range validation & UTMRL Task Management UPIU codec (P1-W3) */
    {
        const uint64_t winStart = UFS_UKE_WINDOWS_FIRST;
        const uint64_t winEnd = UFS_UKE_WINDOWS_LAST;
        uint8_t unmapCdb[10] = { 0x42u, 0, 0, 0, 0, 0, 0, 0, 24u, 0 };
        uint8_t unmapOk[24] = {
            0x00u, 22u, 0x00u, 16u, 0, 0, 0, 0,
            0x00u, 0x00u, 0x00u, 0x00u, 0x01u, 0xEFu, 0x3Bu, 0x00u,
            0, 0, 0, 16u,                            /* 16 blocks */
            0, 0, 0, 0
        };
        uint8_t unmapGpt[24] = {
            0x00u, 22u, 0x00u, 16u, 0, 0, 0, 0,
            0, 0, 0, 0, 0x00u, 0x00u, 0x00u, 0x01u, /* Primary GPT LBA 1 */
            0, 0, 0, 1u,
            0, 0, 0, 0
        };
        uint8_t unmapBackupGpt[24] = {
            0x00u, 22u, 0x00u, 16u, 0, 0, 0, 0,
            0x00u, 0x00u, 0x00u, 0x00u, 0x03u, 0xB1u, 0x47u, 0xFAu,
            0, 0, 0, 2u,                             /* crosses past winEnd */
            0, 0, 0, 0
        };
        UKE_UFSHCI_UTMRD tm;
        uint8_t ocs = 0xFFu, svc = 0xFFu;

        CHECK(UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), unmapOk, sizeof(unmapOk), 0u, winStart, winEnd) == 1);
        CHECK(UkeUfsIsUnmapPayloadAllowed(1u, 0u, unmapCdb, sizeof(unmapCdb), unmapOk, sizeof(unmapOk), 0u, winStart, winEnd) == 0);
        CHECK(UkeUfsIsUnmapPayloadAllowed(0u, 1u, unmapCdb, sizeof(unmapCdb), unmapOk, sizeof(unmapOk), 0u, winStart, winEnd) == 0);
        CHECK(UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), unmapGpt, sizeof(unmapGpt), 0u, winStart, winEnd) == 0);
        CHECK(UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), unmapBackupGpt, sizeof(unmapBackupGpt), 0u, winStart, winEnd) == 0);
        CHECK(UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), unmapOk, 12u, 0u, winStart, winEnd) == 0);
        CHECK(UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), NULL, 24u, 0u, winStart, winEnd) == 0);

        CHECK(!UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), unmapOk, sizeof(unmapOk), 0u, 0u, 0u));
        CHECK(!UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), unmapOk, sizeof(unmapOk), 0u, winEnd, winStart));
        unmapCdb[8] = 8u;
        CHECK(!UkeUfsIsUnmapPayloadAllowed(0u, 0u, unmapCdb, sizeof(unmapCdb), unmapOk, sizeof(unmapOk), 0u, winStart, winEnd));

        UkeUfsEncodeTmRequest(&tm, 0xC3u, 0x02u, UFS_TM_FUNC_ABORT_TASK, 0x07u);
        CHECK(tm.Dw0 == (1u << 24));
        CHECK((tm.Dw2 & 0xFFu) == UFS_TRD_OCS_INIT);
        CHECK(tm.TmReq[0] == UFS_UPIU_TX_TASK_REQ);
        CHECK(tm.TmReq[2] == 0x02u && tm.TmReq[3] == 0xC3u && tm.TmReq[5] == UFS_TM_FUNC_ABORT_TASK);
        CHECK(tm.TmReq[15] == 0x02u && tm.TmReq[19] == 0x07u);

        tm.Dw2 = UFS_TRD_OCS_SUCCESS;
        tm.TmResp[0] = UFS_UPIU_TX_TASK_RESP;
        tm.TmResp[6] = 0x00u;
        tm.TmResp[15] = UFS_TM_RESP_COMPLETE;
        UkeUfsDecodeTmResponse(&tm, &ocs, &svc);
        CHECK(ocs == UFS_TRD_OCS_SUCCESS && svc == UFS_TM_RESP_COMPLETE);
    }

    /* 7. Read-only RPMB WLUN 0xC4 helpers & strict write-blocking safety gate */
    {
        uint8_t frame[512];
        uint8_t cdb[12];
        uint8_t unitDesc[0x23];
        const UKE_UFSHCI_QUERY_UPIU* q = (const UKE_UFSHCI_QUERY_UPIU*)slot.ReqBytes;

        UkeUfsEncodeQueryDesc(&slot, 0xB1u, 0x02u, 0xC4u, 0x23u);
        CHECK(q->Hdr.TransType == UFS_UPIU_TX_QUERY_REQ);
        CHECK(q->Hdr.QueryFuncOrRsvd == UFS_QUERY_FUNC_STD_READ);
        CHECK(q->Opcode == UFS_QUERY_OP_READ_DESC);
        CHECK(q->Idn == 0x02u && q->Index == 0xC4u);
        CHECK(q->LengthBe == UkeSwap16(0x23u));

        memset(frame, 0, sizeof(frame));
        /* Blocked opcodes: 0x0000, 0x0001 (Write Key), 0x0003 (Auth Write), 0xFFFF */
        CHECK(UkeUfsRpmbIsReadOnlyFrame(NULL) == 0);
        CHECK(UkeUfsRpmbIsReadOnlyFrame(frame) == 0);
        frame[510] = 0x00u; frame[511] = 0x01u;
        CHECK(UkeUfsRpmbIsReadOnlyFrame(frame) == 0);
        frame[510] = 0x00u; frame[511] = 0x03u;
        CHECK(UkeUfsRpmbIsReadOnlyFrame(frame) == 0);
        frame[510] = 0xFFu; frame[511] = 0xFFu;
        CHECK(UkeUfsRpmbIsReadOnlyFrame(frame) == 0);
        /* Allowed read-only opcodes: 0x0002 (Get Counter), 0x0004 (Auth Read), 0x0005 (Read Result) */
        frame[510] = 0x00u; frame[511] = 0x02u;
        CHECK(UkeUfsRpmbIsReadOnlyFrame(frame) == 1);
        frame[510] = 0x00u; frame[511] = 0x04u;
        CHECK(UkeUfsRpmbIsReadOnlyFrame(frame) == 1);
        frame[510] = 0x00u; frame[511] = 0x05u;
        CHECK(UkeUfsRpmbIsReadOnlyFrame(frame) == 1);

        UkeUfsRpmbBuildSecOutCdb(cdb, 512u);
        CHECK(cdb[0] == 0xB5u && cdb[1] == 0xECu && cdb[2] == 0x00u && cdb[3] == 0x01u);
        CHECK(cdb[6] == 0x00u && cdb[7] == 0x00u && cdb[8] == 0x02u && cdb[9] == 0x00u);

        UkeUfsRpmbBuildSecInCdb(cdb, 4096u);
        CHECK(cdb[0] == 0xA2u && cdb[1] == 0xECu && cdb[2] == 0x00u && cdb[3] == 0x01u);
        CHECK(cdb[6] == 0x00u && cdb[7] == 0x00u && cdb[8] == 0x10u && cdb[9] == 0x00u);

        memset(unitDesc, 0, sizeof(unitDesc));
        unitDesc[0x13] = 0x80u; /* 128 * 128 KiB = 16 MiB = 32768 512B sectors */
        CHECK(UkeUfsRpmbCalcNumSectors(0x03u, unitDesc, sizeof(unitDesc)) == 32768u);
        unitDesc[0x13] = 0x00u;
        unitDesc[0x10] = 0x01u; /* qLogicalBlockCount lo32 = 0x00010000 (256B units) -> 32768 512B sectors */
        CHECK(UkeUfsRpmbCalcNumSectors(0x02u, unitDesc, sizeof(unitDesc)) == 32768u);
    }

    /* 8. Surgical GPT-metadata-only A/B slot switch guards & WRITE_ATTR query encoder */
    {
        uint8_t unitDesc[0x24];
        const UKE_UFSHCI_QUERY_UPIU* q = (const UKE_UFSHCI_QUERY_UPIU*)slot.ReqBytes;

        UkeUfsEncodeQueryWriteAttr(&slot, 0xB2u, UFS_QUERY_ATTR_BOOT_LUN_EN, 2u);
        CHECK(q->Hdr.TransType == UFS_UPIU_TX_QUERY_REQ);
        CHECK(q->Hdr.QueryFuncOrRsvd == UFS_QUERY_FUNC_STD_WRITE);
        CHECK(q->Opcode == UFS_QUERY_OP_WRITE_ATTR);
        CHECK(q->Idn == UFS_QUERY_ATTR_BOOT_LUN_EN);
        CHECK(q->ValueBe == UkeSwap32(2u));

        memset(unitDesc, 0, sizeof(unitDesc));
        /* qLogicalBlockCount = 499712 (0x0007A000) for Pad 7 LUN4 */
        unitDesc[0x10] = 0x07u; unitDesc[0x11] = 0xA0u; unitDesc[0x12] = 0x00u;
        CHECK(UkeUfsParseUnitLogicalBlockCount(unitDesc, sizeof(unitDesc)) == 499712ull);
        CHECK(UkeUfsParseUnitLogicalBlockCount(unitDesc, 0x10u) == 0ull);

        /* Allowed: Primary GPT (LBA 1..5) and Backup GPT (last 16 LBAs) on LUN 0,1,2,4 */
        CHECK(UkeUfsIsGptMetadataRangeAllowed(4u, 1ull, 1u, 499712ull) == 1);
        CHECK(UkeUfsIsGptMetadataRangeAllowed(4u, 2ull, 3u, 499712ull) == 1);
        CHECK(UkeUfsIsGptMetadataRangeAllowed(0u, 2ull, 4u, 30709760ull) == 1);
        CHECK(UkeUfsIsGptMetadataRangeAllowed(4u, 499705ull, 3u, 499712ull) == 1);
        CHECK(UkeUfsIsGptMetadataRangeAllowed(4u, 499711ull, 1u, 499712ull) == 1);
        CHECK(UkeUfsIsGptMetadataRangeAllowed(1u, 1ull, 1u, 3072ull) == 1);
        CHECK(UkeUfsIsGptMetadataRangeAllowed(2u, 3067ull, 1u, 3072ull) == 1);

        /* Denied: MBR LBA 0, any payload LBA >= 6, >4 blocks, forbidden LUNs (3, 5, 0xC4) */
        CHECK(UkeUfsIsGptMetadataRangeAllowed(4u, 0ull, 1u, 499712ull) == 0);
        CHECK(UkeUfsIsGptMetadataRangeAllowed(4u, 6ull, 1u, 499712ull) == 0);
        CHECK(UkeUfsIsGptMetadataRangeAllowed(4u, 75910ull, 1u, 499712ull) == 0); /* boot_a */
        CHECK(UkeUfsIsGptMetadataRangeAllowed(4u, 499695ull, 1u, 499712ull) == 0); /* just before backup window */
        CHECK(UkeUfsIsGptMetadataRangeAllowed(4u, 2ull, 5u, 499712ull) == 0);
        CHECK(UkeUfsIsGptMetadataRangeAllowed(3u, 1ull, 1u, 2048ull) == 0);
        CHECK(UkeUfsIsGptMetadataRangeAllowed(5u, 1ull, 1u, 16384ull) == 0);
        CHECK(UkeUfsIsGptMetadataRangeAllowed(0xC4u, 1ull, 1u, 32768ull) == 0);
    }

    {
        uint8_t unit[0x13] = {0};
        uint64_t blocks = UFS_UKE_WINDOWS_LAST + 1u;
        for (unsigned int i = 0u; i < 8u; ++i) {
            unit[0x12u - i] = (uint8_t)(blocks >> (i * 8u));
        }
        unit[0x0A] = 12u;
        CHECK(UkeUfsUnitHasWriteGeometry(unit, sizeof(unit), UFS_UKE_WINDOWS_LAST));
        CHECK(!UkeUfsUnitHasWriteGeometry(unit, sizeof(unit), UFS_UKE_WINDOWS_LAST + 1u));
        CHECK(!UkeUfsUnitHasWriteGeometry(unit, sizeof(unit) - 1u, UFS_UKE_WINDOWS_LAST));
        unit[0x0A] = 9u;
        CHECK(!UkeUfsUnitHasWriteGeometry(unit, sizeof(unit), UFS_UKE_WINDOWS_LAST));
        CHECK(UkeUfsParseDumpArgumentString("resume=1") == 4u);
        CHECK(UkeUfsParseDumpArgumentString("hiber=10") == 0u);
        CHECK(UkeUfsParseDumpArgumentString("dump=20") == 0u);
    }
    CHECK(UkeUfsEncodeAhit(0u, 150u) == 0u);
    CHECK(UkeUfsEncodeAhit(UFS_CAP_AH8, 0u) == 0u);
    CHECK(UkeUfsEncodeAhit(UFS_CAP_AH8, 1u) == 1000u);
    CHECK(UkeUfsEncodeAhit(UFS_CAP_AH8, 150u) == ((3u << 10) | 150u));
    CHECK(UkeUfsEncodeAhit(UFS_CAP_AH8, 1024u) == ((4u << 10) | 103u));
    CHECK(UkeUfsEncodeAhit(UFS_CAP_AH8, UFS_AHIT_MAX_MS + 1u) == 0u);
    CHECK(!UkeUfsDmaRangeValid(0x180000000ull, 4096u, 0u));
    CHECK(UkeUfsDmaRangeValid(0x180000000ull, 4096u, UFS_CAP_64AS));
    CHECK(!UkeUfsDmaRangeValid(0xFFFFFFFCull, 8u, 0u));
    CHECK(!UkeUfsDmaRangeValid(UINT64_MAX - 3u, 8u, UFS_CAP_64AS));
    CHECK(!UkeUfsAppendPrdtSegment(slot.Prdt, UFS_DUMP_MAX_PRDT_ENTRIES, 0u, 0x1000u, 4095u));
    CHECK(!UkeUfsIsWriteAllowed(0u, 0u, (const uint8_t[]){0x7Fu}, 1u, 0u,
                                UFS_UKE_WINDOWS_FIRST, UFS_UKE_WINDOWS_LAST));
    test_crypto();
    test_scm_ice();
    printf("UKE_UFS_HOST_TEST=PASS (%u assertions passed)\n", checks);
    return 0;
}
