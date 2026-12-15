// SPDX-License-Identifier: MIT
#pragma once

#pragma warning(push)
#pragma warning(disable: 4201 4214 4324)
#include <miniport.h>
#include <storport.h>
#pragma warning(pop)
#include <srbhelper.h>
#ifdef _M_ARM64
#include <intrin.h>
#endif

#ifndef REG_BINARY
#define REG_BINARY 3u
#endif
#ifndef REG_DWORD
#define REG_DWORD  4u
#endif

FORCEINLINE VOID UkeUfsMemZero(_Out_writes_bytes_all_(Len) PVOID Dst, _In_ SIZE_T Len) {
    volatile UCHAR* p = (volatile UCHAR*)Dst;
    SIZE_T i;
    for (i = 0u; i < Len; ++i) {
        p[i] = 0u;
    }
}

FORCEINLINE VOID UkeUfsMemBarrier(VOID) {
#ifdef _M_ARM64
    __dsb(_ARM64_BARRIER_SY);
#else
    _ReadWriteBarrier();
#endif
}

#include "uke_ufs_hw.h"
#include "uke_ufs_codec.h"
#include "uke_ufs_crypto.h"
#include "uke_ufs_ice.h"
#include "uke_ufs_handoff.h"
#include "uke_ufs_vlun.h"
#include "../include/uke_ufs_rpmb_if.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _UKE_UFS_TELEMETRY {
    ULONG Magic;
    ULONG Version;
    ULONG Size;
    ULONG Cap;
    ULONG Ver;
    ULONG Cfg1Before;
    ULONG Cfg1After;
    ULONG Sys1ClkAfter;
    ULONG CoreClkBefore;
    ULONG CoreClkAfter;
    ULONG Vendor9007Result;
    ULONG LinkStartupTries;
    ULONG LinkHcs;
    ULONG NopResult;
    ULONG DeviceInitResult;
    ULONG LocalMaxHsGear;
    ULONG PeerMaxHsGear;
    ULONG PeerAdapt009F;
    ULONG HsInitStatus; /* 0=not run, 1=HS ok, 2=skipped, >=10 error step */
    ULONG HsUpmsHcs;
    ULONG NegotiatedPwrMode;
    ULONG NegotiatedTxGear;
    ULONG NegotiatedRxGear;
    ULONG NegotiatedSeries;
    ULONG ActiveTxLanes;
    ULONG ActiveRxLanes;
    ULONG Uecpa;
    ULONG Reserved;
    ULONG G4AttemptStatus; /* 0=not attempted, 1=G4 ok, >=10 G4 fail before G3 fallback */
    ULONG G4UpmsHcs;
    ULONG G4Uecpa;
    ULONG ConfigFlags;     /* Bit0=ReadOnlyMode, Bit1=WriteWindowActive */
} UKE_UFS_TELEMETRY;

#define UKE_UFS_TELEMETRY_MAGIC   0x5346554Bu /* 'KUFS' */
#define UKE_UFS_TELEMETRY_VERSION 2u

typedef struct _UKE_UFS_SRB_EXT {
    UCHAR   Slot;
    BOOLEAN Active;
    BOOLEAN UsedBounce;
    UCHAR   CdbOpcode;
    UCHAR   Lun;
    UCHAR   ReservedPad[3];
    ULONG   AllocLength;   /* data buffer size at submission (REPORT LUNS patch) */
    PVOID   MappedBuffer;
} UKE_UFS_SRB_EXT, *PUKE_UFS_SRB_EXT;

typedef struct _UKE_UFS_EXTENSION {
    PVOID               MmioBase;
    ULONG               MmioLength;
    BOOLEAN             AdapterReady;
    BOOLEAN             InReset;
    UCHAR               DumpMode;        /* 0=normal, non-zero=crash/hiber/mark/resume */
    BOOLEAN             ControllerStopped;
    BOOLEAN             WriteGeometryValid;

    ULONG               MaxScsiSlots;    /* 31 in normal mode, 1 in dump mode */
    ULONG               InternalSlot;    /* 31 in normal mode, 0 in dump mode */
    ULONG               PoolBytes;       /* normal or dump common-buffer allocation */
    ULONG               MaxTransferLength;

    UKE_UFS_CONFIG      Config;
    UKE_UFS_TELEMETRY   Telemetry;
    /*
     * Inline crypto (P2, read-only): keyslot bindings checked on every request. Empty until a key is bound,
     * so requests stay plain; CryptoCap.NumSlots == 0 when the controller has no AES-256-XTS/4 KiB unit.
     */
    UKE_UFS_CRYPTO_CAP   CryptoCap;
    UKE_UFS_CRYPTO_TABLE Crypto;
    UKE_ICE              Ice;            /* HWKM v2 engine at UFS + 0x4000 (Ice.Supported after probe) */
    UKE_SCM_SHM          ScmShm;         /* 8 KiB of the uncached pool, bridged only during SCM calls */
    /*
     * Wrapped userdata keys from AuxiliaryOS (copied from the reserved page in FindAdapter, page cleared). With
     * a valid handoff ICE is enabled before every HCE and the metadata key programmed after a passive init, so
     * ordinary reads inside userdata come back with the dm-default-key layer removed.
     */
    UKE_HANDOFF          Handoff;
    ULONG                HandoffCopy[UKE_HANDOFF_PAGE / 4u];  /* scratch for the page, cleared after parsing */
    LONG                 HandoffResult;  /* UKE_HANDOFF_* of the parse, 1 = no handoff range */
    LONG                 IceEnableResult;
    LONG                 MetaProgramResult;
    LONG                 MetaBindResult;
    /*
     * WriteBooster (volatile device flags, set after every init; no data written): registry WriteBooster=0 turns it
     * off. Result: 0 not run, 1 on, 2 not supported, 3 no shared buffer, 4 descriptor read failed, 5 SET FLAG
     * failed, 6 flag reads back 0, 7 LU-dedicated buffer (not handled)
     */
    ULONG                WriteBoosterEnable;
    /*
     * StorSynchronizeFullDuplex (registry FullDuplex, default 1): StartIo runs at DISPATCH beside the ISR instead of
     * at DIRQL under the interrupt lock; every StartIo access to state the ISR changes already goes through
     * StorPortSynchronizeAccess. PerfOptsResult: bit 31 = StorPortInitializePerfOpts accepted, low bits = flags set.
     */
    ULONG                FullDuplex;
    ULONG                PerfOptsResult;
    LONG                 WriteBoosterResult;
    ULONG                KeyReloads;     /* metadata key programmed again after a bus reset */
    BOOLEAN              CryptoEngaged;  /* ICE enabled before the last HCE, CGE set */
    /* userdata as a read-only disk with a synthesized GPT on LUN 7 (uke_ufs_vlun.h), once the key is loaded */
    UKE_VLUN             Vlun;
    ULONG                VlunDiag[6];    /* UKEDIAG0 counters */
    /* handoff v2: blocks of the VHDX files AuxiliaryOS checked, writable through the virtual LUN only */
    UKE_WRITE_LIST       Writable;
    LONG                 WritableResult; /* UKE_HANDOFF_* of the copy and check, 1 = none handed over */
    UKE_VLUN_WRITE_STATS WriteStats;
    /* DE (and CE) keys of the handoff: ICE slot 1 + i, software secrets for the f2fs driver's name keys */
    ULONG                FbeCount;
    UKE_VLUN_FBE_KEY     FbeKeys[UKE_VLUN_MAX_FBE];
    uint32_t             FbeHandle[UKE_VLUN_MAX_FBE];
    LONG                 FbeResult[UKE_VLUN_MAX_FBE];
    BOOLEAN              FbeDerived;
    UKE_UFS_DUMP_PRIVATE_DATA DumpData;
    UKE_UFS_SRB_EXT      DumpSrb;

    /* Uncached DMA buffers aligned to 4 KiB */
    PVOID               RawUncachedBase;
    PUCHAR              PoolVirt;
    STOR_PHYSICAL_ADDRESS PoolPhys;
    UKE_UFSHCI_UTRD*    Utrl;
    UKE_UFSHCI_UTMRD*   Utmrl;
    UKE_UFS_UCD_SLOT*   Ucds;
    UINT64              UcdsPhysBase;
    PUCHAR              DumpBounceVirt;
    UINT64              DumpBouncePhys;
    PUCHAR              RpmbBounceVirt;  /* 16 KiB normal-mode-only RPMB bounce (NULL in dump mode) */
    UINT64              RpmbBouncePhys;

    /* Active SCSI slots (0..MaxScsiSlots - 1) synchronized by StorPort StartIo/ISR */
    volatile ULONG      ActiveSlotMask;
    volatile BOOLEAN    InternalSlotBusy;
    UCHAR               NextTaskTag;
    UCHAR               Reserved2[2];
    PVOID               SlotSrbs[UFS_MAX_TRD_SLOTS];
} UKE_UFS_EXTENSION, *PUKE_UFS_EXTENSION;

FORCEINLINE ULONG UkeUfsRegRead(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Offset) {
    return StorPortReadRegisterUlong(Ext, (PULONG)((PUCHAR)Ext->MmioBase + Offset));
}

FORCEINLINE VOID UkeUfsRegWrite(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Offset, _In_ ULONG Value) {
    StorPortWriteRegisterUlong(Ext, (PULONG)((PUCHAR)Ext->MmioBase + Offset), Value);
}

VOID UkeUfsInitDefaultConfig(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN IsDumpMode);
VOID UkeUfsSanitizeConfig(_In_ PUKE_UFS_EXTENSION Ext);
VOID UkeUfsReadConfig(_In_ PUKE_UFS_EXTENSION Ext);
VOID UkeUfsSaveTelemetry(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive);
BOOLEAN UkeUfsCanWriteLun(_In_ PUKE_UFS_EXTENSION Ext, _In_ UCHAR Lun);
VOID UkeUfsDisableAhit(_In_ PUKE_UFS_EXTENSION Ext);
BOOLEAN UkeUfsWaitDoorbell(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Mask, _In_ ULONG TimeoutUs);
BOOLEAN UkeUfsStopController(_In_ PUKE_UFS_EXTENSION Ext);
BOOLEAN UkeUfsSyncCacheLun(_In_ PUKE_UFS_EXTENSION Ext, _In_ UCHAR Lun);
BOOLEAN UkeUfsSendTaskMgmt(_In_ PUKE_UFS_EXTENSION Ext, _In_ UCHAR Lun, _In_ UCHAR TmFunc, _In_ UCHAR TargetTaskTag);
ULONG UkeUfsRpmbGetInfo(_In_ PUKE_UFS_EXTENSION Ext, _Out_ UKE_UFS_RPMB_INFO_DATA* OutInfo);
ULONG UkeUfsRpmbReadFrames(
    _In_ PUKE_UFS_EXTENSION Ext,
    _Inout_ UKE_UFS_RPMB_READ_HDR* Hdr,
    _Out_writes_bytes_(RspBufCap) PUCHAR RspBuf,
    _In_ ULONG RspBufCap
);
ULONG UkeUfsGptWriteLbas(
    _In_ PUKE_UFS_EXTENSION Ext,
    _Inout_ UKE_UFS_GPT_WRITE_HDR* Hdr,
    _In_reads_bytes_(DataLen) const UCHAR* Data,
    _In_ ULONG DataLen
);
ULONG UkeUfsSetBootLunEn(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG BootLunEn);

BOOLEAN UkeUfsSendUic(
    _In_ PUKE_UFS_EXTENSION Ext,
    _In_ ULONG Cmd,
    _In_ ULONG Arg1,
    _In_ ULONG Arg2,
    _In_ ULONG Arg3,
    _Out_opt_ PULONG OutResult,
    _Out_opt_ PULONG OutValue,
    _In_ BOOLEAN AtPassive
);

BOOLEAN UkeUfsDmeGet(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Attr, _In_ ULONG Sel, _Out_ PULONG Val, _In_ BOOLEAN AtPassive);
BOOLEAN UkeUfsDmeSet(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Attr, _In_ ULONG Sel, _In_ ULONG Val, _In_ BOOLEAN AtPassive);
BOOLEAN UkeUfsDmePeerGet(_In_ PUKE_UFS_EXTENSION Ext, _In_ ULONG Attr, _In_ ULONG Sel, _Out_ PULONG Val, _In_ BOOLEAN AtPassive);

BOOLEAN UkeUfsInitController(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive);

ULONG UkeUfsReadDwordParam(_In_ PUKE_UFS_EXTENSION Ext, _In_ PUCHAR Name, _In_ ULONG Default);
/* uke_ufs_cryptoinit.c: opt-in (CryptoProbe registry DWORD) read-only check of the SCM and ICE paths */
VOID UkeUfsCryptoProbe(_In_ PUKE_UFS_EXTENSION Ext);
/* uke_ufs_cryptoinit.c: key handoff (FindAdapter), HCE value with ICE (InitController), metadata key (passive) */
VOID UkeUfsConsumeHandoff(_In_ PUKE_UFS_EXTENSION Ext, _In_ PPORT_CONFIGURATION_INFORMATION ConfigInfo);
ULONG UkeUfsHceEnableValue(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive);
VOID UkeUfsActivateMetadataKey(_In_ PUKE_UFS_EXTENSION Ext, _In_ BOOLEAN AtPassive);

/* uke_ufs_smc.c */
void UkeUfsSmc(void* ctx, const uint64_t a[8], uint64_t r[4]);
void UkeUfsScmSleepMs(void* ctx, uint32_t ms);
uint32_t UkeUfsIceRead(void* ctx, uint32_t offset);
void UkeUfsIceWrite(void* ctx, uint32_t offset, uint32_t value);
void UkeUfsIceDelayUs(void* ctx, uint32_t us);

#ifdef __cplusplus
}
#endif
