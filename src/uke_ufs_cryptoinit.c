// SPDX-License-Identifier: MIT
/*
 * Opt-in probe of the inline crypto prerequisites, run once after a passive initialization. It never
 * programs a key and never touches userdata. Level (registry DWORD "CryptoProbe", default 0 = off):
 *   1  SCM only: call availability of the ES / SHM bridge calls, one bridge create + delete on our own
 *      8 KiB uncached area (no data in it).
 *   2  plus ICE register reads (version, fuses, BIST, HWKM status). Needs the ICE core clock left running
 *      by the loader: a gated ICE can fault on access.
 *   3  plus UkeIceEnable (HWKM init writes, no key).
 * Results go to the "UkeUfsCryptoProbe" registry value (UKE_UFS_CRYPTO_PROBE).
 */
#include "uke_ufs.h"

#define UKE_UFS_CRYPTO_PROBE_MAGIC 0x43534655u   /* 'UFSC' */

typedef struct _UKE_UFS_CRYPTO_PROBE {
    ULONG Magic;
    ULONG Version;
    ULONG Size;
    ULONG Level;
    ULONG Ccap;
    ULONG NumSlots;         /* AES-256-XTS / 4 KiB keyslots, 0 = none */
    ULONG ScmAvail;         /* bit0 SET_ICE_KEY_V2, 1 CLEAR_ICE_KEY, 2 DERIVE_SW_SECRET, 3 bridge create, 4 delete */
    LONG  BridgeResult;     /* create (and delete) result, 1 = not attempted */
    ULONG BridgeHandleLo;
    LONG  IceProbe;         /* 1 = not attempted */
    ULONG IceVersion;
    ULONG IceFuse;
    ULONG IceBist;
    LONG  IceEnable;        /* 1 = not attempted */
    ULONG KmStatus;
    ULONG HwkmIp;
    ULONG ShmPhysLo;
    ULONG ShmPhysHi;
} UKE_UFS_CRYPTO_PROBE;

static VOID UkeUfsSaveCryptoProbe(_In_ PUKE_UFS_EXTENSION Ext, _In_ const UKE_UFS_CRYPTO_PROBE* Probe) {
    ULONG len = sizeof(*Probe);
    PUCHAR buf = StorPortAllocateRegistryBuffer(Ext, &len);
    if (buf != NULL) {
        if (len >= sizeof(*Probe)) {
            StorPortCopyMemory(buf, (PVOID)Probe, sizeof(*Probe));
            (VOID)StorPortRegistryWrite(Ext, (PUCHAR)"UkeUfsCryptoProbe", 1, REG_BINARY, buf, sizeof(*Probe));
        }
        StorPortFreeRegistryBuffer(Ext, buf);
    }
}

VOID UkeUfsCryptoProbe(_In_ PUKE_UFS_EXTENSION Ext) {
    UKE_UFS_CRYPTO_PROBE p;
    UKE_SCM_OPS scm = {Ext, UkeUfsSmc, UkeUfsScmSleepMs};
    ULONG level;

    if (Ext->DumpMode != 0u || Ext->ScmShm.Virt == NULL) {
        return;
    }
    level = UkeUfsReadDwordParam(Ext, (PUCHAR)"CryptoProbe", 0u);
    if (level == 0u) {
        return;
    }
    UkeUfsMemZero(&p, sizeof(p));
    p.Magic = UKE_UFS_CRYPTO_PROBE_MAGIC;
    p.Version = 1u;
    p.Size = sizeof(p);
    p.Level = level;
    p.Ccap = (Ext->Telemetry.Cap & UFS_CAP_CRYPTO_SUPPORT) ? UkeUfsRegRead(Ext, UFS_REG_CCAP) : 0u;
    p.NumSlots = Ext->CryptoCap.NumSlots;
    p.BridgeResult = 1;
    p.IceProbe = 1;
    p.IceEnable = 1;
    p.ShmPhysLo = (ULONG)Ext->ScmShm.Phys;
    p.ShmPhysHi = (ULONG)(Ext->ScmShm.Phys >> 32);

    p.ScmAvail = (UkeScmIsAvailable(&scm, UKE_SCM_SVC_ES, UKE_SCM_ES_SET_ICE_KEY_V2) ? 1u : 0u) |
                 (UkeScmIsAvailable(&scm, UKE_SCM_SVC_ES, UKE_SCM_ES_CLEAR_ICE_KEY) ? 2u : 0u) |
                 (UkeScmIsAvailable(&scm, UKE_SCM_SVC_ES, UKE_SCM_ES_DERIVE_SW_SECRET) ? 4u : 0u) |
                 (UkeScmIsAvailable(&scm, UKE_SCM_SVC_MP, UKE_SCM_MP_SHM_BRIDGE_CREATE) ? 8u : 0u) |
                 (UkeScmIsAvailable(&scm, UKE_SCM_SVC_MP, UKE_SCM_MP_SHM_BRIDGE_DELETE) ? 16u : 0u);
    if ((p.ScmAvail & 0x18u) == 0x18u && !Ext->ScmShm.Retained) {
        uint64_t handle = 0;
        p.BridgeResult = UkeScmBridgeCreate(&scm, Ext->ScmShm.Phys, UKE_SCM_SHM_SIZE, &handle);
        p.BridgeHandleLo = (ULONG)handle;
        if (p.BridgeResult == UKE_SCM_OK) {
            int d = UkeScmBridgeDelete(&scm, handle);
            if (d != UKE_SCM_OK) {
                Ext->ScmShm.Retained = 1u;      /* never reuse an area the secure world may still map */
                p.BridgeResult = UKE_SCM_ERETAINED;
            }
        }
    }

    if (level >= 2u) {
        UKE_ICE_IO io = {Ext, UkeUfsIceRead, UkeUfsIceWrite, UkeUfsIceDelayUs};
        ULONG span = Ext->MmioLength > UKE_ICE_OFFSET_IN_UFS ? Ext->MmioLength - UKE_ICE_OFFSET_IN_UFS : 0u;
        p.IceProbe = UkeIceProbe(&Ext->Ice, &io, span);
        p.IceVersion = Ext->Ice.Version;
        if (span >= UKE_ICE_MIN_LENGTH) {
            p.IceFuse = UkeUfsIceRead(Ext, UKE_ICE_REG_FUSE_SETTING);
            p.IceBist = UkeUfsIceRead(Ext, UKE_ICE_REG_BIST_STATUS);
        }
        if (level >= 3u && p.IceProbe == UKE_ICE_OK) {
            p.IceEnable = UkeIceEnable(&Ext->Ice);
            p.KmStatus = Ext->Ice.KmStatus;
            p.HwkmIp = Ext->Ice.HwkmIpVersion;
        }
    }
    UkeUfsSaveCryptoProbe(Ext, &p);
}
