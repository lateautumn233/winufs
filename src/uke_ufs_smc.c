// SPDX-License-Identifier: MIT
/* SMC conduit and delays for uke_ufs_scm / uke_ufs_ice in the miniport (ARM64, SMCCC 1.1, x0..x7 in, x0..x3 out) */
#include "uke_ufs.h"

void UkeUfsSmc(void* ctx, const uint64_t a[8], uint64_t r[4]) {
    register uint64_t x0 __asm__("x0") = a[0];
    register uint64_t x1 __asm__("x1") = a[1];
    register uint64_t x2 __asm__("x2") = a[2];
    register uint64_t x3 __asm__("x3") = a[3];
    register uint64_t x4 __asm__("x4") = a[4];
    register uint64_t x5 __asm__("x5") = a[5];
    register uint64_t x6 __asm__("x6") = a[6];
    register uint64_t x7 __asm__("x7") = a[7];
    (void)ctx;
    __asm__ volatile("smc #0"
                     : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7)
                     :
                     : "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory");
    r[0] = x0;
    r[1] = x1;
    r[2] = x2;
    r[3] = x3;
}

void UkeUfsScmSleepMs(void* ctx, uint32_t ms) {
    (void)ctx;
    StorPortStallExecution(ms * 1000u);
}

uint32_t UkeUfsIceRead(void* ctx, uint32_t offset) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)ctx;
    return StorPortReadRegisterUlong(ext, (PULONG)((PUCHAR)ext->MmioBase + UKE_ICE_OFFSET_IN_UFS + offset));
}

void UkeUfsIceWrite(void* ctx, uint32_t offset, uint32_t value) {
    PUKE_UFS_EXTENSION ext = (PUKE_UFS_EXTENSION)ctx;
    StorPortWriteRegisterUlong(ext, (PULONG)((PUCHAR)ext->MmioBase + UKE_ICE_OFFSET_IN_UFS + offset), value);
}

void UkeUfsIceDelayUs(void* ctx, uint32_t us) {
    (void)ctx;
    StorPortStallExecution(us);
}
