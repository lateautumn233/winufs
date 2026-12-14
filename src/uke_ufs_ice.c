// SPDX-License-Identifier: MIT
#include "uke_ufs_ice.h"

static uint32_t rd(const UKE_ICE* ice, uint32_t off) {
    return ice->Io.Read(ice->Io.Ctx, off);
}

static void wr(const UKE_ICE* ice, uint32_t off, uint32_t v) {
    ice->Io.Write(ice->Io.Ctx, off, v);
}

static void delay(const UKE_ICE* ice, uint32_t us) {
    if (ice->Io.DelayUs) {
        ice->Io.DelayUs(ice->Io.Ctx, us);
    }
}

int UkeIceProbe(UKE_ICE* ice, const UKE_ICE_IO* io, uint32_t length) {
    uint32_t major, minor, step;

    if (!ice || !io || !io->Read || !io->Write) {
        return UKE_ICE_EINVAL;
    }
    for (uint32_t i = 0u; i < sizeof(*ice); ++i) {
        ((volatile uint8_t*)ice)[i] = 0u;
    }
    ice->Io = *io;
    ice->Length = length;
    if (length < UKE_ICE_MIN_LENGTH) {
        return UKE_ICE_ENOTSUP;
    }
    ice->Version = rd(ice, UKE_ICE_REG_VERSION);
    major = ice->Version >> 24;
    minor = (ice->Version >> 16) & 0xFFu;
    step = ice->Version & 0xFFFFu;
    /* HWKM v2 from ICE 3.2.1 on (Linux / AuxOS qcom_ice_check_supported) */
    if (!(major > 3u || (major == 3u && (minor >= 3u || (minor == 2u && step >= 1u))))) {
        return UKE_ICE_ENOTSUP;
    }
    if (rd(ice, UKE_ICE_REG_FUSE_SETTING) & UKE_ICE_FUSE_BLOCKS_KEYS) {
        return UKE_ICE_ENOTSUP;
    }
    ice->Supported = 1u;
    return UKE_ICE_OK;
}

int UkeIceEnable(UKE_ICE* ice) {
    uint32_t v, waited = 0u;

    if (!ice || !ice->Supported) {
        return UKE_ICE_ENOTSUP;
    }
    ice->Ready = 0u;
    v = rd(ice, UKE_ICE_REG_ADVANCED_CONTROL) | UKE_ICE_LOW_POWER_ENABLE;
    wr(ice, UKE_ICE_REG_ADVANCED_CONTROL, v);
    v |= UKE_ICE_OPTIMIZATION_ENABLE;
    delay(ice, 5u);
    wr(ice, UKE_ICE_REG_ADVANCED_CONTROL, v);
    (void)rd(ice, UKE_ICE_REG_ADVANCED_CONTROL);
    delay(ice, 5u);
    /* leave legacy mode before any HWKM register is touched (SM8750 faults on earlier HWKM reads) */
    wr(ice, UKE_ICE_REG_CONTROL, rd(ice, UKE_ICE_REG_CONTROL) & ~UKE_ICE_LEGACY_MODE);
    while (rd(ice, UKE_ICE_REG_BIST_STATUS) & UKE_ICE_BIST_BUSY) {
        if (waited >= UKE_ICE_BIST_TIMEOUT_US) {
            return UKE_ICE_ETIMEOUT;
        }
        delay(ice, UKE_ICE_BIST_POLL_US);
        waited += UKE_ICE_BIST_POLL_US;
    }
    ice->KmStatus = rd(ice, UKE_ICE_REG_HWKM_TZ_KM_STATUS);   /* AuxOS only warns when bits are missing */
    wr(ice, UKE_ICE_REG_HWKM_TZ_KM_CTL, UKE_ICE_HWKM_DISABLE_CRC);
    for (uint32_t i = 0u; i < UKE_ICE_HWKM_BBAC_COUNT; ++i) {
        wr(ice, UKE_ICE_REG_HWKM_BBAC0 + i * 4u, 0xFFFFFFFFu);
    }
    wr(ice, UKE_ICE_REG_HWKM_IRQ_STATUS, UKE_ICE_HWKM_CLEAR_RSP_FIFO);
    ice->HwkmIpVersion = rd(ice, UKE_ICE_REG_HWKM_VERSION);
    if ((ice->HwkmIpVersion >> 24) != 2u) {
        return UKE_ICE_ENOTSUP;
    }
    ice->Ready = 1u;
    return UKE_ICE_OK;
}

void UkeIceInvalidate(UKE_ICE* ice) {
    if (ice) {
        ice->Ready = 0u;
    }
}

int UkeIceTranslateSlot(const UKE_ICE* ice, uint32_t slot, uint32_t* hwkmSlot) {
    uint32_t offset;
    if (!ice || !hwkmSlot) {
        return UKE_ICE_EINVAL;
    }
    if (!ice->Ready) {
        return UKE_ICE_ENOTREADY;
    }
    offset = (ice->HwkmIpVersion >> 16) == 0x0200u ? 10u : 0u;
    if (slot > (0xFFFFFFFFu - offset) / 2u) {
        return UKE_ICE_EINVAL;
    }
    *hwkmSlot = slot * 2u + offset;
    return UKE_ICE_OK;
}

static int slot_valid(const UKE_ICE* ice, uint32_t slot) {
    /* the CRYPTOCFG array ends where the HWKM block starts (at most 127 slots) */
    return slot < 0x10000u && UKE_ICE_REG_CRYPTOCFG(slot) + 4u <= UKE_ICE_HWKM &&
           UKE_ICE_REG_CRYPTOCFG(slot) + 4u <= ice->Length;
}

int UkeIceProgramKey(UKE_ICE* ice, const UKE_SCM_OPS* scm, UKE_SCM_SHM* shm, uint32_t slot,
                     const uint8_t* wrappedKey, uint32_t keyLen) {
    uint32_t hwkm, cfg = UKE_ICE_CFG_ENABLE | UKE_ICE_CFG_AES_256_XTS | UKE_ICE_DATA_UNIT_4096;
    int r;

    if (!ice || !wrappedKey || keyLen != UKE_SCM_WRAPPED_KEY_SIZE || !slot_valid(ice, slot)) {
        return UKE_ICE_EINVAL;
    }
    r = UkeIceTranslateSlot(ice, slot, &hwkm);
    if (r) {
        return r;
    }
    wr(ice, UKE_ICE_REG_CRYPTOCFG(slot), 0u);
    r = UkeScmIceSetKey(scm, shm, hwkm, wrappedKey, keyLen);
    if (r) {
        return r;
    }
    wr(ice, UKE_ICE_REG_CRYPTOCFG(slot), cfg);
    return rd(ice, UKE_ICE_REG_CRYPTOCFG(slot)) == cfg ? UKE_ICE_OK : UKE_ICE_EIO;
}

int UkeIceEvictKey(UKE_ICE* ice, const UKE_SCM_OPS* scm, uint32_t slot) {
    uint32_t hwkm;
    int r;

    if (!ice || !slot_valid(ice, slot)) {
        return UKE_ICE_EINVAL;
    }
    r = UkeIceTranslateSlot(ice, slot, &hwkm);
    if (r) {
        return r;
    }
    wr(ice, UKE_ICE_REG_CRYPTOCFG(slot), 0u);
    return UkeScmIceClearKey(scm, hwkm);
}
