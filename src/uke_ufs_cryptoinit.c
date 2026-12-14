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

/*
 * FindAdapter: the AuxiliaryOS key handoff page is the 4 KiB memory resource after the register span (64 KiB
 * from version 2, with the writable ranges after the page). Copy it, clear it whatever it held, and unmap it.
 * Off with the registry DWORD KeyHandoff = 0 (the region is still cleared).
 */
VOID UkeUfsConsumeHandoff(_In_ PUKE_UFS_EXTENSION Ext, _In_ PPORT_CONFIGURATION_INFORMATION ConfigInfo) {
    Ext->HandoffResult = 1;
    Ext->WritableResult = 1;
    Ext->Writable.Count = 0u;
    Ext->WriteStats.FirstRefused = ~0ull;
    Ext->IceEnableResult = 1;
    Ext->MetaProgramResult = 1;
    UkeHandoffWipe(&Ext->Handoff, sizeof(Ext->Handoff));
    if (Ext->DumpMode != 0u || ConfigInfo->AccessRanges == NULL) {
        return;
    }
    for (ULONG i = 0u; i < ConfigInfo->NumberOfAccessRanges; ++i) {
        ACCESS_RANGE r = (*ConfigInfo->AccessRanges)[i];
        PUCHAR page;
        if (!r.RangeInMemory || (r.RangeLength != UKE_HANDOFF_PAGE && r.RangeLength != UKE_HANDOFF_REGION) ||
            r.RangeStart.QuadPart == SM8750_UFS_BASE ||
            (r.RangeStart.QuadPart & (UKE_HANDOFF_PAGE - 1)) != 0) {
            continue;
        }
        page = (PUCHAR)StorPortGetDeviceBase(Ext, ConfigInfo->AdapterInterfaceType, ConfigInfo->SystemIoBusNumber,
                                             r.RangeStart, r.RangeLength, FALSE);
        if (page == NULL) {
            continue;
        }
        /* aligned 32-bit reads only: the mapping is device memory */
        for (ULONG j = 0u; j < UKE_HANDOFF_PAGE / 4u; ++j) {
            Ext->HandoffCopy[j] = ((volatile ULONG*)page)[j];
        }
        Ext->HandoffResult = UkeHandoffParse((const uint8_t*)Ext->HandoffCopy, UKE_HANDOFF_PAGE, &Ext->Handoff);
        UkeHandoffWipe(Ext->HandoffCopy, sizeof(Ext->HandoffCopy));
        /* the writable ranges: (start, count) little-endian 32-bit pairs, checked before they count */
        if (Ext->HandoffResult == UKE_HANDOFF_OK && Ext->Handoff.WriteCount != 0u) {
            if (r.RangeLength == UKE_HANDOFF_REGION &&
                Ext->Handoff.WriteOffset + (uint64_t)Ext->Handoff.WriteCount * 8u <= r.RangeLength) {
                volatile ULONG* w = (volatile ULONG*)(page + Ext->Handoff.WriteOffset);
                for (ULONG j = 0u; j < Ext->Handoff.WriteCount; ++j) {
                    Ext->Writable.Ranges[j].Start = w[2u * j];
                    Ext->Writable.Ranges[j].Count = w[2u * j + 1u];
                }
                Ext->WritableResult = UkeWriteListCheck(Ext->Writable.Ranges, Ext->Handoff.WriteCount,
                                                        Ext->Handoff.BlockCount);
            } else {
                Ext->WritableResult = UKE_HANDOFF_EINVAL;
            }
            if (Ext->WritableResult == UKE_HANDOFF_OK) {
                Ext->Writable.Count = Ext->Handoff.WriteCount;
            }
        }
        for (ULONG j = 0u; j < r.RangeLength / 4u; ++j) {
            ((volatile ULONG*)page)[j] = 0u;
        }
        UkeUfsMemBarrier();
        StorPortFreeDeviceBase(Ext, page);
        if (Ext->HandoffResult == UKE_HANDOFF_OK &&
            (UkeUfsReadDwordParam(Ext, (PUCHAR)"KeyHandoff", 1u) == 0u ||
             UkeHandoffFind(&Ext->Handoff, UKE_HANDOFF_ROLE_METADATA) == NULL)) {
            UkeHandoffWipe(&Ext->Handoff, sizeof(Ext->Handoff));
            Ext->HandoffResult = UKE_HANDOFF_EMPTY;
        }
        if (Ext->HandoffResult != UKE_HANDOFF_OK) {
            Ext->Writable.Count = 0u;
        }
        /*
         * The virtual userdata LUN exists from the start: StorPort sends REPORT LUNS once, before the passive
         * initialization. Until the metadata key is loaded its partition reads are refused (DATA PROTECT).
         */
        if (Ext->HandoffResult == UKE_HANDOFF_OK && UkeUfsReadDwordParam(Ext, (PUCHAR)"VirtualLun", 1u) != 0u) {
            ULONG lun = UkeUfsReadDwordParam(Ext, (PUCHAR)"VirtualLunNumber", UKE_VLUN_DEFAULT_LUN);
            (VOID)UkeVlunInit(&Ext->Vlun, (uint8_t)lun, (uint8_t)Ext->Handoff.Lun, Ext->Handoff.StartLba,
                              Ext->Handoff.BlockCount, Ext->Handoff.PartitionGuid);
        }
        return;
    }
}

/*
 * HCE value for a controller enable: with a handoff, ICE is initialized first and CGE set (AuxOS order). Only
 * MMIO and short stalls, so it also runs in the DIRQL re-initialization after a bus reset.
 */
ULONG UkeUfsHceEnableValue(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive) {
    UKE_ICE_IO io = {Ext, UkeUfsIceRead, UkeUfsIceWrite, UkeUfsIceDelayUs};
    ULONG span = Ext->MmioLength > UKE_ICE_OFFSET_IN_UFS ? Ext->MmioLength - UKE_ICE_OFFSET_IN_UFS : 0u;
    int r;

    UNREFERENCED_PARAMETER(AtPassive);
    Ext->CryptoEngaged = FALSE;
    if (!Ext->Handoff.Valid || Ext->DumpMode != 0u || Ext->CryptoCap.NumSlots == 0u) {
        return UFS_HCE_ENABLE;
    }
    r = Ext->Ice.Supported ? UKE_ICE_OK : UkeIceProbe(&Ext->Ice, &io, span);
    if (r == UKE_ICE_OK) {
        r = UkeIceEnable(&Ext->Ice);
    }
    Ext->IceEnableResult = r;
    if (r != UKE_ICE_OK) {
        return UFS_HCE_ENABLE;
    }
    Ext->CryptoEngaged = TRUE;
    return UFS_HCE_ENABLE | UFS_HCE_CRYPTO_ENABLE;
}

typedef struct _UKE_UFS_KEY_HANDOFF_STATUS {
    ULONG Magic;            /* 'UFKS' */
    ULONG Version;
    LONG  HandoffResult;
    ULONG Count;
    ULONG Roles;            /* bit n = role n present */
    ULONG Lun;
    ULONG StartLbaLo;
    ULONG StartLbaHi;
    ULONG BlockCountLo;
    ULONG BlockCountHi;
    LONG  IceEnableResult;
    ULONG CryptoEngaged;
    LONG  BindResult;
    LONG  ProgramResult;
    ULONG KmStatus;
    ULONG HwkmIp;
    LONG  WritableResult;   /* version 2 */
    ULONG WritableRanges;
} UKE_UFS_KEY_HANDOFF_STATUS;

/*
 * After a controller init (passive, or the DIRQL one after a bus reset): bind the metadata key to ICE slot 0
 * over userdata and program it. The secure calls are bounded (INTERRUPTED and EBUSY retry limits); requests
 * into userdata are refused until the key is marked programmed. The registry status only at passive level.
 */
VOID UkeUfsActivateMetadataKey(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive) {
    UKE_SCM_OPS scm = {Ext, UkeUfsSmc, UkeUfsScmSleepMs};
    const UKE_HANDOFF_KEY* meta = UkeHandoffFind(&Ext->Handoff, UKE_HANDOFF_ROLE_METADATA);
    UKE_UFS_KEY_HANDOFF_STATUS st;
    uint32_t handle = 0u;
    int bind = 1, prog = 1;

    if (meta != NULL && Ext->CryptoEngaged && Ext->Ice.Ready && Ext->ScmShm.Virt != NULL && !Ext->ScmShm.Retained) {
        bind = UkeUfsCryptoBind(&Ext->Crypto, UKE_UFS_KEY_METADATA, 0u, (uint8_t)Ext->Handoff.Lun,
                                Ext->Handoff.StartLba, Ext->Handoff.BlockCount, NULL, &handle);
        if (bind == UKE_UFS_CRYPTO_OK) {
            prog = UkeIceProgramKey(&Ext->Ice, &scm, &Ext->ScmShm, 0u, meta->Wrapped, meta->Size);
            if (prog == UKE_ICE_OK) {
                (VOID)UkeUfsCryptoMarkProgrammed(&Ext->Crypto, handle);
            }
        }
    }
    Ext->MetaProgramResult = prog;
    Ext->MetaBindResult = bind;

    /*
     * FBE keys: every handed-over DE/CE key in its own slot over userdata. The software secret is derived once
     * (passive): it only depends on the wrapped key, not on the slot.
     */
    if (prog == UKE_ICE_OK) {
        ULONG n = 0u;
        for (ULONG i = 0u; i < Ext->Handoff.Count && n < UKE_VLUN_MAX_FBE; ++i) {
            const UKE_HANDOFF_KEY* k = &Ext->Handoff.Keys[i];
            uint32_t h = 0u;
            int r;
            if (k->Role == UKE_HANDOFF_ROLE_METADATA) {
                continue;
            }
            if (!Ext->FbeDerived) {
                Ext->FbeKeys[n].Role = (uint8_t)k->Role;
                for (ULONG j = 0u; j < 16u; ++j) {
                    Ext->FbeKeys[n].KeyId[j] = k->KeyId[j];
                }
                r = AtPassive ? UkeScmDeriveSwSecret(&scm, &Ext->ScmShm, k->Wrapped, k->Size, Ext->FbeKeys[n].Secret) :
                                UKE_ICE_ENOTREADY;
                if (r != 0) {
                    Ext->FbeResult[n] = r;
                    UkeHandoffWipe(Ext->FbeKeys[n].Secret, sizeof(Ext->FbeKeys[n].Secret));
                    n++;
                    continue;
                }
            }
            r = UkeUfsCryptoBind(&Ext->Crypto, UKE_UFS_KEY_FBE, (uint8_t)(1u + n), (uint8_t)Ext->Handoff.Lun,
                                 Ext->Handoff.StartLba, Ext->Handoff.BlockCount, k->KeyId, &h);
            if (r == UKE_UFS_CRYPTO_OK) {
                r = UkeIceProgramKey(&Ext->Ice, &scm, &Ext->ScmShm, 1u + n, k->Wrapped, k->Size);
                if (r == UKE_ICE_OK) {
                    (VOID)UkeUfsCryptoMarkProgrammed(&Ext->Crypto, h);
                }
            }
            Ext->FbeHandle[n] = h;
            Ext->FbeResult[n] = r;
            n++;
        }
        Ext->FbeCount = n;
        if (AtPassive) {
            Ext->FbeDerived = TRUE;
        }
    }
    if (!AtPassive) {
        return;
    }

    UkeUfsMemZero(&st, sizeof(st));
    st.Magic = 0x534B4655u;
    st.Version = 2u;
    st.WritableResult = Ext->WritableResult;
    st.WritableRanges = Ext->Writable.Count;
    st.HandoffResult = Ext->HandoffResult;
    st.Count = Ext->Handoff.Count;
    for (ULONG i = 0u; i < Ext->Handoff.Count && i < UKE_HANDOFF_ENTRIES; ++i) {
        st.Roles |= 1u << (Ext->Handoff.Keys[i].Role & 31u);
    }
    st.Lun = Ext->Handoff.Lun;
    st.StartLbaLo = (ULONG)Ext->Handoff.StartLba;
    st.StartLbaHi = (ULONG)(Ext->Handoff.StartLba >> 32);
    st.BlockCountLo = (ULONG)Ext->Handoff.BlockCount;
    st.BlockCountHi = (ULONG)(Ext->Handoff.BlockCount >> 32);
    st.IceEnableResult = Ext->IceEnableResult;
    st.CryptoEngaged = Ext->CryptoEngaged ? 1u : 0u;
    st.BindResult = bind;
    st.ProgramResult = prog;
    st.KmStatus = Ext->Ice.KmStatus;
    st.HwkmIp = Ext->Ice.HwkmIpVersion;
    {
        ULONG len = sizeof(st);
        PUCHAR buf = StorPortAllocateRegistryBuffer(Ext, &len);
        if (buf != NULL) {
            if (len >= sizeof(st)) {
                StorPortCopyMemory(buf, &st, sizeof(st));
                (VOID)StorPortRegistryWrite(Ext, (PUCHAR)"UkeUfsKeyHandoff", 1, REG_BINARY, buf, sizeof(st));
            }
            StorPortFreeRegistryBuffer(Ext, buf);
        }
    }
}
