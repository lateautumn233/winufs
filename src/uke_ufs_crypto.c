// SPDX-License-Identifier: MIT
#include "uke_ufs_crypto.h"

static void crypto_zero(void* dst, size_t len) {
    volatile uint8_t* p = (volatile uint8_t*)dst;
    while (len--) {
        *p++ = 0u;
    }
}

static int key_id_equal(const uint8_t* a, const uint8_t* b) {
    uint8_t diff = 0u;
    for (unsigned int i = 0u; i < 16u; ++i) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0u;
}

static int key_id_zero(const uint8_t* a) {
    uint8_t any = 0u;
    for (unsigned int i = 0u; i < 16u; ++i) {
        any |= a[i];
    }
    return any == 0u;
}

int UkeUfsParseCryptoCap(uint32_t cap, uint32_t ccap, const uint32_t* entries, uint32_t entryCount,
                         UKE_UFS_CRYPTO_CAP* out) {
    uint32_t count = ccap & 0xFFu;

    if (!out || !(cap & UFS_CAP_CRYPTO_SUPPORT) || !count || count > entryCount || !entries) {
        return 0;
    }
    for (uint32_t i = 0u; i < count; ++i) {
        uint32_t e = entries[i];
        if ((e & 0xFFu) == UFS_CRYPTO_ALG_AES_XTS && ((e >> 16) & 0xFFu) == UFS_CRYPTO_KEY_256 &&
            (((e >> 8) & 0xFFu) & UFS_CRYPTO_DU_4096)) {
            out->NumSlots = ((ccap >> 8) & 0xFFu) + 1u;
            out->CapIndex = i;
            return 1;
        }
    }
    return 0;
}

void UkeUfsEncodeUtrdCrypto(UKE_UFSHCI_UTRD* utrd, uint8_t cci, uint64_t dun) {
    utrd->Dw0 = (utrd->Dw0 & ~0xFFu) | UFS_UTRD_DW0_CE | cci;
    utrd->Dw1 = (uint32_t)dun;
    utrd->Dw3 = (uint32_t)(dun >> 32);
}

void UkeUfsCryptoInit(UKE_UFS_CRYPTO_TABLE* table, uint32_t numSlots) {
    crypto_zero(table, sizeof(*table));
    table->Generation = 1u;
    table->NumSlots = numSlots > 256u ? 256u : numSlots;
}

static uint32_t make_handle(const UKE_UFS_CRYPTO_TABLE* table, uint32_t index) {
    return (table->Generation << 8) | (index + 1u);
}

static UKE_UFS_KEYSLOT* lookup(const UKE_UFS_CRYPTO_TABLE* table, uint32_t handle) {
    uint32_t index = (handle & 0xFFu) - 1u;
    if ((handle >> 8) != table->Generation || index >= UKE_UFS_CRYPTO_MAX_KEYS ||
        !table->Keys[index].Used) {
        return (UKE_UFS_KEYSLOT*)0;
    }
    return (UKE_UFS_KEYSLOT*)&table->Keys[index];
}

int UkeUfsCryptoBind(UKE_UFS_CRYPTO_TABLE* table, UKE_UFS_KEY_PURPOSE purpose, uint8_t slot, uint8_t lun,
                     uint64_t startLba, uint64_t blockCount, const uint8_t keyId[16], uint32_t* handle) {
    uint32_t free = UKE_UFS_CRYPTO_MAX_KEYS;

    if (!handle || (purpose != UKE_UFS_KEY_METADATA && purpose != UKE_UFS_KEY_FBE) || slot >= table->NumSlots ||
        !blockCount || startLba + blockCount < startLba) {
        return UKE_UFS_CRYPTO_EINVAL;
    }
    if (purpose == UKE_UFS_KEY_FBE ? (!keyId || key_id_zero(keyId)) : (keyId && !key_id_zero(keyId))) {
        return UKE_UFS_CRYPTO_EINVAL;
    }
    for (uint32_t i = 0u; i < UKE_UFS_CRYPTO_MAX_KEYS; ++i) {
        const UKE_UFS_KEYSLOT* k = &table->Keys[i];
        if (!k->Used) {
            if (free == UKE_UFS_CRYPTO_MAX_KEYS) {
                free = i;
            }
            continue;
        }
        if (k->Slot == slot || (purpose == UKE_UFS_KEY_METADATA && k->Purpose == UKE_UFS_KEY_METADATA) ||
            (purpose == UKE_UFS_KEY_FBE && k->Purpose == UKE_UFS_KEY_FBE && key_id_equal(k->KeyId, keyId))) {
            return UKE_UFS_CRYPTO_EBUSY;
        }
    }
    if (free == UKE_UFS_CRYPTO_MAX_KEYS) {
        return UKE_UFS_CRYPTO_EBUSY;
    }
    {
        UKE_UFS_KEYSLOT* k = &table->Keys[free];
        crypto_zero(k, sizeof(*k));
        k->Used = 1u;
        k->Purpose = (uint8_t)purpose;
        k->Slot = slot;
        k->Lun = lun;
        k->StartLba = startLba;
        k->BlockCount = blockCount;
        if (purpose == UKE_UFS_KEY_FBE) {
            for (unsigned int i = 0u; i < 16u; ++i) {
                k->KeyId[i] = keyId[i];
            }
        }
    }
    *handle = make_handle(table, free);
    return UKE_UFS_CRYPTO_OK;
}

int UkeUfsCryptoSlot(const UKE_UFS_CRYPTO_TABLE* table, uint32_t handle, uint8_t* slot) {
    const UKE_UFS_KEYSLOT* k = lookup(table, handle);
    if (!k) {
        return UKE_UFS_CRYPTO_ESTALE;
    }
    *slot = k->Slot;
    return UKE_UFS_CRYPTO_OK;
}

int UkeUfsCryptoMarkProgrammed(UKE_UFS_CRYPTO_TABLE* table, uint32_t handle) {
    UKE_UFS_KEYSLOT* k = lookup(table, handle);
    if (!k) {
        return UKE_UFS_CRYPTO_ESTALE;
    }
    k->Programmed = 1u;
    return UKE_UFS_CRYPTO_OK;
}

void UkeUfsCryptoReset(UKE_UFS_CRYPTO_TABLE* table) {
    for (uint32_t i = 0u; i < UKE_UFS_CRYPTO_MAX_KEYS; ++i) {
        table->Keys[i].Programmed = 0u;
    }
}

void UkeUfsCryptoRevokeAll(UKE_UFS_CRYPTO_TABLE* table) {
    uint32_t generation = table->Generation + 1u, slots = table->NumSlots;
    const UKE_WRITE_LIST* writable = table->Writable;
    if ((generation << 8) >> 8 != generation || !generation) {
        generation = 1u;     /* wrapped: stale handles of generation 1 are long gone */
    }
    crypto_zero(table, sizeof(*table));
    table->Generation = generation;
    table->NumSlots = slots;
    table->Writable = writable;
}

int UkeUfsCryptoFindFbe(const UKE_UFS_CRYPTO_TABLE* table, const uint8_t keyId[16], uint32_t* handle) {
    for (uint32_t i = 0u; i < UKE_UFS_CRYPTO_MAX_KEYS; ++i) {
        const UKE_UFS_KEYSLOT* k = &table->Keys[i];
        if (k->Used && k->Purpose == UKE_UFS_KEY_FBE && key_id_equal(k->KeyId, keyId)) {
            *handle = make_handle(table, i);
            return UKE_UFS_CRYPTO_OK;
        }
    }
    return UKE_UFS_CRYPTO_ESTALE;
}

/* [lba, lba + blocks) inside the binding; blocks > 0 */
static int inside(const UKE_UFS_KEYSLOT* k, uint8_t lun, uint64_t lba, uint32_t blocks) {
    return lun == k->Lun && lba >= k->StartLba && lba - k->StartLba <= k->BlockCount &&
           blocks <= k->BlockCount - (lba - k->StartLba);
}

int UkeUfsCryptoCheckFbeRead(const UKE_UFS_CRYPTO_TABLE* table, uint32_t handle, uint8_t lun, uint64_t lba,
                             uint32_t blocks, uint64_t dun, int isWrite, uint8_t* cci) {
    const UKE_UFS_KEYSLOT* k = lookup(table, handle);

    if (!k || k->Purpose != UKE_UFS_KEY_FBE) {
        return UKE_UFS_CRYPTO_ESTALE;
    }
    if (isWrite || !blocks || lba + blocks < lba) {
        return UKE_UFS_CRYPTO_EINVAL;
    }
    /* IV_INO_LBLK_64: the file block part must not carry into the inode number */
    if ((uint64_t)(uint32_t)dun + (blocks - 1u) > 0xFFFFFFFFull) {
        return UKE_UFS_CRYPTO_EINVAL;
    }
    if (!inside(k, lun, lba, blocks)) {
        return UKE_UFS_CRYPTO_ERANGE;
    }
    if (!k->Programmed) {
        return UKE_UFS_CRYPTO_ENOTREADY;
    }
    *cci = k->Slot;
    return UKE_UFS_CRYPTO_OK;
}

int UkeUfsCryptoMetadataFor(const UKE_UFS_CRYPTO_TABLE* table, uint8_t lun, uint64_t lba, uint32_t blocks,
                            int isWrite, uint8_t* cci, uint64_t* dun) {
    const UKE_UFS_KEYSLOT* k = (const UKE_UFS_KEYSLOT*)0;
    uint64_t end = lba + blocks;

    for (uint32_t i = 0u; i < UKE_UFS_CRYPTO_MAX_KEYS; ++i) {
        if (table->Keys[i].Used && table->Keys[i].Purpose == UKE_UFS_KEY_METADATA) {
            k = &table->Keys[i];
        }
    }
    if (!k || lun != k->Lun || !blocks) {
        return 0;
    }
    if (end < lba) {
        return UKE_UFS_CRYPTO_EINVAL;
    }
    if (end <= k->StartLba || lba >= k->StartLba + k->BlockCount) {
        return 0;                                   /* does not touch the partition */
    }
    if (!inside(k, lun, lba, blocks)) {
        return UKE_UFS_CRYPTO_ERANGE;               /* straddles its edge */
    }
    /* a write only inside one checked range of the VHDX files (second check after the virtual LUN) */
    if (isWrite && !UkeWriteListContains(table->Writable, lba - k->StartLba, blocks)) {
        return UKE_UFS_CRYPTO_EINVAL;
    }
    if (!k->Programmed) {
        return UKE_UFS_CRYPTO_ENOTREADY;
    }
    *cci = k->Slot;
    *dun = lba - k->StartLba;
    return 1;
}

static uint32_t be(const uint8_t* p, unsigned int n) {
    uint32_t v = 0u;
    for (unsigned int i = 0u; i < n; ++i) {
        v = (v << 8) | p[i];
    }
    return v;
}

int UkeUfsCdbRwRange(const uint8_t* cdb, uint8_t cdbLen, uint64_t* lba, uint32_t* blocks) {
    int kind;
    if (!cdb || !cdbLen) {
        return 0;
    }
    switch (cdb[0]) {
    case 0x08u: case 0x0Au:     /* READ(6) / WRITE(6) */
        if (cdbLen < 6u) {
            return 0;
        }
        *lba = ((uint32_t)(cdb[1] & 0x1Fu) << 16) | be(cdb + 2, 2u);
        *blocks = cdb[4] ? cdb[4] : 256u;
        kind = cdb[0] == 0x08u ? 1 : 2;
        break;
    case 0x28u: case 0x2Au:     /* READ(10) / WRITE(10) */
        if (cdbLen < 10u) {
            return 0;
        }
        *lba = be(cdb + 2, 4u);
        *blocks = be(cdb + 7, 2u);
        kind = cdb[0] == 0x28u ? 1 : 2;
        break;
    case 0xA8u: case 0xAAu:     /* READ(12) / WRITE(12) */
        if (cdbLen < 12u) {
            return 0;
        }
        *lba = be(cdb + 2, 4u);
        *blocks = be(cdb + 6, 4u);
        kind = cdb[0] == 0xA8u ? 1 : 2;
        break;
    case 0x88u: case 0x8Au:     /* READ(16) / WRITE(16) */
        if (cdbLen < 16u) {
            return 0;
        }
        *lba = ((uint64_t)be(cdb + 2, 4u) << 32) | be(cdb + 6, 4u);
        *blocks = be(cdb + 10, 4u);
        kind = cdb[0] == 0x88u ? 1 : 2;
        break;
    default:
        return 0;
    }
    return kind;
}

int UkeUfsCryptoForCdb(const UKE_UFS_CRYPTO_TABLE* table, uint8_t lun, const uint8_t* cdb, uint8_t cdbLen,
                       uint32_t transferBytes, uint8_t* cci, uint64_t* dun) {
    uint64_t lba;
    uint32_t blocks;
    int kind = UkeUfsCdbRwRange(cdb, cdbLen, &lba, &blocks), r;

    if (!kind || !blocks) {
        return 0;
    }
    r = UkeUfsCryptoMetadataFor(table, lun, lba, blocks, kind == 2, cci, dun);
    if (r == 1 && (uint64_t)transferBytes != (uint64_t)blocks * 4096u) {
        return UKE_UFS_CRYPTO_EINVAL;   /* the engine needs whole 4 KiB data units, exactly as addressed */
    }
    return r;
}
