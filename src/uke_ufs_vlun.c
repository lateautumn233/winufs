// SPDX-License-Identifier: MIT
#include "uke_ufs_vlun.h"

/* Basic Data partition type EBD0A0A2-B9E5-4433-87C0-68B6B72699C7, on-disk order */
static const uint8_t basic_data[16] = {0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44,
                                       0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7};

static void zero(uint8_t* p, uint32_t n) {
    for (uint32_t i = 0u; i < n; ++i) p[i] = 0u;
}

static void copy(uint8_t* d, const uint8_t* s, uint32_t n) {
    for (uint32_t i = 0u; i < n; ++i) d[i] = s[i];
}

static void le16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void le32(uint8_t* p, uint32_t v) { le16(p, v); le16(p + 2, v >> 16); }
static void le64(uint8_t* p, uint64_t v) { le32(p, (uint32_t)v); le32(p + 4, (uint32_t)(v >> 32)); }
static void be16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void be32(uint8_t* p, uint32_t v) { be16(p, v >> 16); be16(p + 2, v); }
static void be64(uint8_t* p, uint64_t v) { be32(p, (uint32_t)(v >> 32)); be32(p + 4, (uint32_t)v); }

static uint32_t crc_update(uint32_t c, const uint8_t* p, uint32_t n) {
    for (uint32_t i = 0u; i < n; ++i) {
        c ^= p ? p[i] : 0u;
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return c;
}

uint32_t UkeVlunCrc32(const uint8_t* p, uint32_t n) {
    return ~crc_update(0xFFFFFFFFu, p, n);
}

int UkeVlunInit(UKE_VLUN* v, uint8_t lun, uint8_t realLun, uint64_t realStart, uint64_t blocks,
                const uint8_t partGuid[16]) {
    zero((uint8_t*)v, (uint32_t)sizeof(*v));
    if (!partGuid || lun >= 8u || realLun >= 8u || lun == realLun || !blocks || realStart > UINT64_MAX - blocks ||
        blocks > UINT64_MAX - UKE_VLUN_PART_START - UKE_VLUN_TAIL) {
        return -1;
    }
    v->Lun = lun;
    v->RealLun = realLun;
    v->RealStart = realStart;
    v->Blocks = blocks;
    v->Total = UKE_VLUN_PART_START + blocks + UKE_VLUN_TAIL;
    /* distinct from the real partition's GUID so Windows sees no duplicate; RFC 4122 variant bits kept */
    for (uint32_t i = 0u; i < 16u; ++i) {
        v->DiskGuid[i] = (uint8_t)(partGuid[i] ^ (i == 15u ? 0x5Au : 0u));
        v->PartGuid[i] = (uint8_t)(partGuid[i] ^ (i == 15u ? 0xA5u : 0u));
    }
    v->Enabled = 1u;
    return 0;
}

/* The one used partition entry (128 bytes) */
static void entry(const UKE_VLUN* v, uint8_t* e) {
    static const char name[] = "userdata";
    zero(e, 128u);
    copy(e, basic_data, 16u);
    copy(e + 16, v->PartGuid, 16u);
    le64(e + 32, UKE_VLUN_PART_START);
    le64(e + 40, UKE_VLUN_PART_START + v->Blocks - 1u);
    le64(e + 48, 0x1000000000000000ull);    /* GPT_BASIC_DATA_ATTRIBUTE_READ_ONLY */
    for (uint32_t i = 0u; name[i]; ++i) le16(e + 56 + 2u * i, (uint8_t)name[i]);
}

/* Block index 0..3 of the entry array: only the first entry is used */
static void entries(const UKE_VLUN* v, uint32_t index, uint8_t* block) {
    zero(block, UKE_VLUN_BLOCK);
    if (index == 0u) {
        entry(v, block);
    }
}

static uint32_t entries_crc(const UKE_VLUN* v) {
    uint8_t e[128];
    entry(v, e);
    return ~crc_update(crc_update(0xFFFFFFFFu, e, 128u), 0, UKE_VLUN_ENTRIES * 128u - 128u);
}

static void header(const UKE_VLUN* v, int backup, uint8_t* block) {
    uint64_t last = v->Total - 1u;
    zero(block, UKE_VLUN_BLOCK);
    copy(block, (const uint8_t*)"EFI PART", 8u);
    le32(block + 8, 0x00010000u);
    le32(block + 12, 92u);
    le64(block + 24, backup ? last : 1u);
    le64(block + 32, backup ? 1u : last);
    le64(block + 40, 2u + UKE_VLUN_ENTRY_BLOCKS);
    le64(block + 48, last - UKE_VLUN_TAIL);
    copy(block + 56, v->DiskGuid, 16u);
    le64(block + 72, backup ? last - UKE_VLUN_TAIL + 1u : 2u);
    le32(block + 80, UKE_VLUN_ENTRIES);
    le32(block + 84, 128u);
    le32(block + 88, entries_crc(v));
    le32(block + 16, UkeVlunCrc32(block, 92u));
}

void UkeVlunSynthBlock(const UKE_VLUN* v, uint64_t vlba, uint8_t* block) {
    uint64_t last = v->Total - 1u;
    zero(block, UKE_VLUN_BLOCK);
    if (vlba == 0u) {
        uint64_t size = last;
        block[446 + 1] = 0x00u;
        block[446 + 2] = 0x02u;
        block[446 + 3] = 0x00u;
        block[446 + 4] = 0xEEu;
        block[446 + 5] = 0xFFu;
        block[446 + 6] = 0xFFu;
        block[446 + 7] = 0xFFu;
        le32(block + 446 + 8, 1u);
        le32(block + 446 + 12, size > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)size);
        block[510] = 0x55u;
        block[511] = 0xAAu;
    } else if (vlba == 1u) {
        header(v, 0, block);
    } else if (vlba >= 2u && vlba < 2u + UKE_VLUN_ENTRY_BLOCKS) {
        entries(v, (uint32_t)(vlba - 2u), block);
    } else if (vlba == last) {
        header(v, 1, block);
    } else if (vlba >= last - UKE_VLUN_ENTRY_BLOCKS && vlba < last) {
        entries(v, (uint32_t)(vlba - (last - UKE_VLUN_ENTRY_BLOCKS)), block);
    }
}

int UkeVlunMap(const UKE_VLUN* v, uint64_t vlba, uint32_t blocks, uint64_t* realLba) {
    uint64_t end, pend;
    if (!v->Enabled || !blocks || vlba >= v->Total || blocks > v->Total - vlba) {
        return UKE_VLUN_EINVAL;
    }
    end = vlba + blocks;
    pend = UKE_VLUN_PART_START + v->Blocks;
    if (end <= UKE_VLUN_PART_START || vlba >= pend) {
        return UKE_VLUN_SYNTH;
    }
    if (vlba >= UKE_VLUN_PART_START && end <= pend) {
        *realLba = v->RealStart + (vlba - UKE_VLUN_PART_START);
        return UKE_VLUN_MAPPED;
    }
    return UKE_VLUN_EINVAL;
}

void UkeVlunReadCdb(uint64_t lba, uint32_t blocks, uint8_t cdb[16]) {
    zero(cdb, 16u);
    cdb[0] = 0x88u;
    be64(cdb + 2, lba);
    be32(cdb + 10, blocks);
}

void UkeVlunWriteCdb(uint64_t lba, uint32_t blocks, int fua, uint8_t cdb[16]) {
    zero(cdb, 16u);
    cdb[0] = 0x8Au;
    cdb[1] = fua ? 0x08u : 0u;
    be64(cdb + 2, lba);
    be32(cdb + 10, blocks);
}

static int put(uint8_t* out, uint32_t alloc, const uint8_t* data, uint32_t n) {
    uint32_t c = n < alloc ? n : alloc;
    copy(out, data, c);
    return (int)c;
}

static void guid_hex(const uint8_t g[16], uint8_t* out) {
    for (uint32_t i = 0u; i < 16u; ++i) {
        out[2 * i] = (uint8_t)"0123456789ABCDEF"[g[i] >> 4];
        out[2 * i + 1] = (uint8_t)"0123456789ABCDEF"[g[i] & 15u];
    }
}

int UkeVlunInquiry(const UKE_VLUN* v, const uint8_t* cdb, uint8_t* out, uint32_t alloc) {
    uint8_t d[96];
    zero(d, sizeof(d));
    if (cdb[1] & 1u) {
        switch (cdb[2]) {
        case 0x00:
            d[1] = 0x00; be16(d + 2, 3u); d[4] = 0x00; d[5] = 0x80; d[6] = 0x83;
            return put(out, alloc, d, 7u);
        case 0x80:
            d[1] = 0x80; be16(d + 2, 32u); guid_hex(v->PartGuid, d + 4);
            return put(out, alloc, d, 36u);
        case 0x83:
            /* one T10 vendor ID designator, ASCII: "WINUFS  " + GUID hex */
            d[1] = 0x83; be16(d + 2, 4u + 40u);
            d[4] = 0x02; d[5] = 0x01; d[7] = 40u;
            copy(d + 8, (const uint8_t*)"WINUFS  ", 8u);
            guid_hex(v->PartGuid, d + 16);
            return put(out, alloc, d, 48u);
        default:
            return -1;
        }
    }
    if (cdb[2] != 0u) {
        return -1;
    }
    d[0] = 0x00;              /* direct access block device */
    d[2] = 0x06;              /* SPC-4 */
    d[3] = 0x02;
    d[4] = 31u;
    d[7] = 0x02;              /* CmdQue */
    copy(d + 8, (const uint8_t*)"WINUFS  ", 8u);
    copy(d + 16, (const uint8_t*)"Android userdata", 16u);
    copy(d + 32, (const uint8_t*)"0001", 4u);
    return put(out, alloc, d, 36u);
}

int UkeVlunReadCapacity10(const UKE_VLUN* v, uint8_t* out, uint32_t alloc) {
    uint8_t d[8];
    uint64_t last = v->Total - 1u;
    be32(d, last > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)last);
    be32(d + 4, UKE_VLUN_BLOCK);
    return put(out, alloc, d, 8u);
}

int UkeVlunReadCapacity16(const UKE_VLUN* v, uint8_t* out, uint32_t alloc) {
    uint8_t d[32];
    zero(d, sizeof(d));
    be64(d, v->Total - 1u);
    be32(d + 8, UKE_VLUN_BLOCK);
    return put(out, alloc, d, 32u);
}

int UkeVlunModeSense(const uint8_t* cdb, int writable, uint8_t* out, uint32_t alloc) {
    uint8_t d[8];
    zero(d, sizeof(d));
    if (cdb[0] == 0x1Au) {
        d[0] = 3u;
        d[2] = writable ? 0u : 0x80u;
        return put(out, alloc, d, 4u);
    }
    d[1] = 6u;
    d[3] = writable ? 0u : 0x80u;
    return put(out, alloc, d, 8u);
}

int UkeVlunWritablePage(const UKE_WRITE_LIST* list, const UKE_VLUN_WRITE_STATS* stats, uint8_t* out,
                        uint32_t alloc) {
    uint8_t d[UKE_VLUN_WRITABLE_HEADER];
    uint32_t count = list && list->Count <= UKE_HANDOFF_WRITE_MAX ? list->Count : 0u, n;
    uint64_t length = UKE_VLUN_WRITABLE_HEADER + (uint64_t)count * 8u;
    if (length - 4u > 0xFFFFu) {
        return -1;
    }
    zero(d, sizeof(d));
    d[1] = UKE_VLUN_VPD_WRITABLE;
    be16(d + 2, (uint32_t)(length - 4u));
    be32(d + 4, count);
    be32(d + 8, stats ? stats->Accepted : 0u);
    be32(d + 12, stats ? stats->Refused : 0u);
    be64(d + 16, stats ? stats->FirstRefused : ~0ull);
    be64(d + 24, UKE_VLUN_PART_START);
    n = put(out, alloc, d, sizeof(d));
    for (uint32_t i = 0u; i < count && n + 8u <= alloc; ++i, n += 8u) {
        be32(out + n, list->Ranges[i].Start);
        be32(out + n + 4u, list->Ranges[i].Count);
    }
    return (int)n;
}

int UkeVlunCheckWrite(const UKE_VLUN* v, const UKE_WRITE_LIST* list, const uint8_t* cdb, uint8_t cdbLen,
                      uint32_t transferBytes, uint64_t* realLba, uint32_t* blocks) {
    uint64_t lba, real = 0u;
    uint32_t n;
    if (!v || !v->Enabled || !cdb || !realLba || !blocks) {
        return 0;
    }
    if (cdb[0] == 0x2Au && cdbLen >= 10u) {
        lba = (uint64_t)cdb[2] << 24 | (uint64_t)cdb[3] << 16 | (uint64_t)cdb[4] << 8 | cdb[5];
        n = (uint32_t)cdb[7] << 8 | cdb[8];
    } else if (cdb[0] == 0x8Au && cdbLen >= 16u) {
        lba = 0u;
        for (uint32_t i = 2u; i < 10u; ++i) {
            lba = lba << 8 | cdb[i];
        }
        n = (uint32_t)cdb[10] << 24 | (uint32_t)cdb[11] << 16 | (uint32_t)cdb[12] << 8 | cdb[13];
    } else {
        return 0;
    }
    if (!n || (uint64_t)n * UKE_VLUN_BLOCK != transferBytes || UkeVlunMap(v, lba, n, &real) != UKE_VLUN_MAPPED ||
        !UkeWriteListContains(list, real - v->RealStart, n)) {
        return 0;
    }
    *realLba = real;
    *blocks = n;
    return 1;
}

int UkeVlunPatchReportLuns(uint8_t lun, uint8_t* data, uint32_t len, uint32_t alloc) {
    uint32_t list, n, valid, out;
    if (len < 8u || alloc < len) {
        return (int)len;
    }
    list = (uint32_t)data[0] << 24 | (uint32_t)data[1] << 16 | (uint32_t)data[2] << 8 | data[3];
    if (list % 8u || list > 0xFFFFFFF0u) {
        return (int)len;
    }
    valid = len - 8u < list ? len - 8u : list;
    n = valid / 8u;
    for (uint32_t i = 0u; i < n; ++i) {
        const uint8_t* e = data + 8u + 8u * i;
        if (e[0] == 0u && e[1] == lun) {
            return -1;
        }
    }
    /*
     * The initiator learns the size from the list length and asks again with a buffer that large when the
     * first one was too small: count the virtual LUN even when its entry does not fit this time.
     */
    if (valid == list && 8u + list + 8u <= alloc) {
        zero(data + 8u + list, 8u);
        data[8u + list + 1u] = lun;
        out = 8u + list + 8u;
    } else {
        out = len;
    }
    be32(data, list + 8u);
    return (int)out;
}

int UkeVlunKeysPage(const UKE_VLUN_FBE_KEY* keys, uint32_t count, uint8_t* out, uint32_t alloc) {
    uint8_t d[8 + UKE_VLUN_MAX_FBE * UKE_VLUN_KEY_ENTRY];
    uint32_t n;
    if (count > UKE_VLUN_MAX_FBE || (count && !keys)) {
        return -1;
    }
    zero(d, sizeof(d));
    n = 8u + count * UKE_VLUN_KEY_ENTRY;
    d[1] = UKE_VLUN_VPD_KEYS;
    be16(d + 2, n - 4u);
    d[4] = (uint8_t)count;
    for (uint32_t i = 0u; i < count; ++i) {
        uint8_t* e = d + 8u + i * UKE_VLUN_KEY_ENTRY;
        e[0] = keys[i].Role;
        e[1] = (uint8_t)i;
        copy(e + 4, keys[i].KeyId, 16u);
        copy(e + 20, keys[i].Secret, 32u);
    }
    n = (uint32_t)put(out, alloc, d, n);
    zero(d, sizeof(d));
    return (int)n;
}

int UkeVlunParseFbeRead(const UKE_VLUN* v, const uint8_t* cdb, uint8_t cdbLen, UKE_VLUN_FBE_READ* r) {
    uint64_t dun = 0u;
    if (!v->Enabled || cdbLen != 16u || cdb[0] != UKE_VLUN_OP_FBE_READ) {
        return -1;
    }
    for (int i = 6; i < 14; ++i) dun = dun << 8 | cdb[i];
    r->KeyIndex = cdb[1];
    r->Block = (uint32_t)cdb[2] << 24 | (uint32_t)cdb[3] << 16 | (uint32_t)cdb[4] << 8 | cdb[5];
    r->Dun = dun;
    r->Blocks = (uint32_t)cdb[14] << 8 | cdb[15];
    if (!r->Blocks || (uint64_t)r->Block + r->Blocks > v->Blocks || r->KeyIndex >= UKE_VLUN_MAX_FBE) {
        return -1;
    }
    return 0;
}
