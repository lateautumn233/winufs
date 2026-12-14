// SPDX-License-Identifier: MIT
#include "uke_ufs_handoff.h"

static uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t le64(const uint8_t* p) {
    return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
}

void UkeHandoffWipe(void* p, uint32_t length) {
    volatile uint8_t* b = (volatile uint8_t*)p;
    for (uint32_t i = 0u; i < length; ++i) {
        b[i] = 0u;
    }
}

int UkeHandoffParse(const uint8_t* page, uint32_t length, UKE_HANDOFF* out) {
    uint32_t count;
    uint64_t start, sectors;

    if (!out) {
        return UKE_HANDOFF_EINVAL;
    }
    UkeHandoffWipe(out, (uint32_t)sizeof(*out));
    if (!page || length < UKE_HANDOFF_PAGE) {
        return UKE_HANDOFF_EINVAL;
    }
    if (le32(page) != UKE_HANDOFF_MAGIC) {
        return UKE_HANDOFF_EMPTY;
    }
    count = le32(page + 8);
    start = le64(page + 16);
    sectors = le64(page + 24);
    if ((le32(page + 4) & 0xFFFFu) != UKE_HANDOFF_VERSION || (le32(page + 4) >> 16) != UKE_HANDOFF_HEADER ||
        count == 0u || count > UKE_HANDOFF_ENTRIES || le32(page + 12) > 0xFFu || le32(page + 32) != 4096u ||
        start == 0u || sectors == 0u || (start % 8u) != 0u || (sectors % 8u) != 0u || start > UINT64_MAX - sectors) {
        return UKE_HANDOFF_EINVAL;
    }
    out->Count = count;
    out->Lun = le32(page + 12);
    out->DataUnit = 4096u;
    out->StartLba = start / 8u;
    out->BlockCount = sectors / 8u;
    for (uint32_t i = 0u; i < 16u; ++i) {
        out->PartitionGuid[i] = page[36 + i];
    }
    for (uint32_t i = 0u; i < count; ++i) {
        const uint8_t* e = page + UKE_HANDOFF_HEADER + i * UKE_HANDOFF_ENTRY;
        UKE_HANDOFF_KEY* k = &out->Keys[i];
        k->Role = le32(e);
        k->Size = le32(e + 4);
        if (k->Role < UKE_HANDOFF_ROLE_METADATA || k->Role > UKE_HANDOFF_ROLE_CE_USER0 || k->Size == 0u ||
            k->Size > UKE_HANDOFF_WRAPPED_MAX) {
            UkeHandoffWipe(out, (uint32_t)sizeof(*out));
            return UKE_HANDOFF_EINVAL;
        }
        for (uint32_t j = 0u; j < i; ++j) {
            if (out->Keys[j].Role == k->Role) {
                UkeHandoffWipe(out, (uint32_t)sizeof(*out));
                return UKE_HANDOFF_EINVAL;
            }
        }
        for (uint32_t j = 0u; j < 16u; ++j) {
            k->KeyId[j] = e[8 + j];
        }
        for (uint32_t j = 0u; j < k->Size; ++j) {
            k->Wrapped[j] = e[24 + j];
        }
    }
    out->Valid = 1u;
    return UKE_HANDOFF_OK;
}

const UKE_HANDOFF_KEY* UkeHandoffFind(const UKE_HANDOFF* h, uint32_t role) {
    if (!h || !h->Valid) {
        return 0;
    }
    for (uint32_t i = 0u; i < h->Count && i < UKE_HANDOFF_ENTRIES; ++i) {
        if (h->Keys[i].Role == role) {
            return &h->Keys[i];
        }
    }
    return 0;
}
