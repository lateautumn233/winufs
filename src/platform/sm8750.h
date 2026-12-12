// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

#define SM8750_UFS_BASE 0x01D84000u
#define SM8750_BAR_MIN  0x304u
#define UFS_REG_MEM_CFG 0x300u
#define UFS_CAP_MCQ (1u << 30)
#define UFS_CAP_LEGACY_REMOVED (1u << 29)
#define UFS_QCOM_REG_SYS1CLK_1US 0xC0u
#define UFS_QCOM_REG_PARAM0 0xD0u
#define UFS_QCOM_REG_UFS_CFG0 0xD8u
#define UFS_QCOM_REG_UFS_CFG1 0xDCu
#define UFS_QCOM_REG_UFS_CFG2 0xE0u
#define UFS_QCOM_REG_HW_VERSION 0xE4u
#define SM8750_CORE_MHZ 403u
#define SM8750_UNIPRO_MHZ 403u
#define SM8750_UNIPRO_40NS 16u

static inline int Sm8750Supported(uint32_t ver, uint32_t hw, uint32_t cap) {
    /* Slot 31 is reserved for internal requests in the legacy transfer list. */
    return ver == 0x400u && (hw >> 28) == 6u &&
           !(cap & UFS_CAP_LEGACY_REMOVED) && (cap & 31u) == 31u;
}

static inline uint32_t Sm8750CoreClock(uint32_t current) {
    return (current & ~0x0FFF0100u) | (SM8750_UNIPRO_MHZ << 16);
}

static inline uint32_t Sm8750Gear(uint32_t requested, uint32_t param0,
                                  uint32_t local, uint32_t peer) {
    uint32_t hw = (param0 >> 4) & 7u;
    if (hw < 2u || hw > 5u) hw = 3u;
    if (requested < 1u || requested > 5u) requested = 3u;
    if (requested > hw) requested = hw;
    if (!local || !peer || local > 5u || peer > 5u) return 0u;
    if (requested > local) requested = local;
    return requested < peer ? requested : peer;
}

static inline uint32_t Sm8750Lanes(uint32_t requested, uint32_t tx, uint32_t rx) {
    if (tx > 2u || rx > 2u || requested > 2u) return 0u;
    if (requested > tx) requested = tx;
    return requested < rx ? requested : rx;
}
