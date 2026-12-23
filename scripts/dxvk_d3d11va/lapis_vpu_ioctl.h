/* lapis_vpu_ioctl.h -- Standalone SM8650 Iris VPU33 Kernel Driver ABI (Decoupled from WDDM) */
#ifndef LAPIS_VPU_IOCTL_H
#define LAPIS_VPU_IOCTL_H

#if defined(_KERNEL_MODE) || defined(_NTDDK_)
#include <ntddk.h>
#else
#include <windows.h>
#include <winioctl.h>
#endif

#define LAPIS_VPU_DEV_W      L"\\Device\\LapisVpu"
#define LAPIS_VPU_SYM_W      L"\\DosDevices\\LapisVpu"
#define LAPIS_VPU_USER_W     L"\\\\.\\LapisVpu"

#define LAPIS_VPU_MAGIC      0x33555056u /* "VPU3" */

#define IOCTL_LAPIS_VPU_PROBE         CTL_CODE(FILE_DEVICE_UNKNOWN, 0x810, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_LAPIS_VPU_POWER_ON      CTL_CODE(FILE_DEVICE_UNKNOWN, 0x811, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_LAPIS_VPU_POWER_OFF     CTL_CODE(FILE_DEVICE_UNKNOWN, 0x812, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_LAPIS_VPU_BOOT_FW       CTL_CODE(FILE_DEVICE_UNKNOWN, 0x813, METHOD_BUFFERED, FILE_ANY_ACCESS)
/* Milestone 2: HFI Gen2 System Init & Decode Session IOCTLs */
#define IOCTL_LAPIS_VPU_SYS_INIT      CTL_CODE(FILE_DEVICE_UNKNOWN, 0x814, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_LAPIS_VPU_OPEN_SESSION  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x815, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_LAPIS_VPU_CLOSE_SESSION CTL_CODE(FILE_DEVICE_UNKNOWN, 0x816, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_LAPIS_VPU_START_STREAM  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x817, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_LAPIS_VPU_STOP_STREAM   CTL_CODE(FILE_DEVICE_UNKNOWN, 0x818, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_LAPIS_VPU_QUEUE_BUFFER     CTL_CODE(FILE_DEVICE_UNKNOWN, 0x819, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_LAPIS_VPU_POLL_EVENT       CTL_CODE(FILE_DEVICE_UNKNOWN, 0x81A, METHOD_BUFFERED, FILE_ANY_ACCESS)
/* Milestone 3: Kernel-DMA backed Bitstream Submit & NV12 Frame Dequeue for Media Foundation MFT */
#define IOCTL_LAPIS_VPU_DRAIN_SESSION    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x81B, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_LAPIS_VPU_SUBMIT_BITSTREAM CTL_CODE(FILE_DEVICE_UNKNOWN, 0x81C, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_LAPIS_VPU_DEQUEUE_FRAME    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x81D, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef struct _LAPIS_VPU_STATUS {
    UINT32 Magic;

    /* GCC Video clocks (0x00100000) */
    UINT32 GccVideoAhbCbcr;    /* 0x32004 */
    UINT32 GccVideoAxi0Cbcr;   /* 0x32018 */

    /* VIDEO_CC (0x0AAF0000) */
    UINT32 VccPll0Mode;        /* 0x0000 */
    UINT32 VccMvs0CmdRcgr;     /* 0x8000 */
    UINT32 VccMvs0CfgRcgr;     /* 0x8004 */
    UINT32 VccMvs0cGdsc;       /* 0x804C */
    UINT32 VccMvs0cCbcr;       /* 0x8064 */
    UINT32 VccMvs0Gdsc;        /* 0x80A4 */
    UINT32 VccMvs0Cbcr;        /* 0x80B8 */

    /* Iris VPU33 (0x0AA00000) -- readable only when MVS0C GDSC PWR_ON=1 */
    UINT32 VpuReadable;
    UINT32 VcodecIdleStatus;   /* 0x000070 */
    UINT32 CtrlInit;           /* 0x0A0048 */
    UINT32 CtrlStatus;         /* 0x0A004C */
    UINT32 QtblInfo;           /* 0x0A0050 */
    UINT32 QtblAddr;           /* 0x0A0054 */
    UINT32 UcRegionAddr;       /* 0x0A0064 */
    UINT32 UcRegionSize;       /* 0x0A0068 */
    UINT32 WrapperIntrStatus;  /* 0x0B000C */
    UINT32 WrapperIntrMask;    /* 0x0B0010 */
    UINT32 WrapperCorePwrSts;  /* 0x0B0080 */
    UINT32 WrapperTzCpuSts;    /* 0x0C0010 */

    /* SMMU & HFI Queue State */
    UINT32 SmmuBypassOk;       /* bit0=SID 0x1940, bit1=SID 0x1947 */
    UINT32 HfiAllocated;
    UINT64 HfiPhysAddr;
    UINT32 HfiBufSize;

    /* Firmware Boot Telemetry */
    UINT32 BootStage;          /* 0=not run, 1=fw open, 2=elf parse, 3=pas_init, 4=pas_mem, 5=pas_auth, 6=hfi_boot, 100=READY */
    UINT32 FwFileSize;
    INT64  SmcLastRet;
    UINT32 BootStatus;         /* NTSTATUS */

    /* Milestone 2: HFI Gen2 Telemetry */
    UINT32 HfiSysInitDone;
    UINT32 HfiCmdTxCount;
    UINT32 HfiMsgRxCount;
    UINT32 ActiveSessions;
} LAPIS_VPU_STATUS;

typedef struct _LAPIS_VPU_SYS_INIT_RESP {
    UINT32 Status;             /* 0 = OK */
    UINT32 RespPackets;
    UINT32 FirstRespType;
    UINT32 FirstRespFlags;
    UINT32 CmdWriteIdx;
    UINT32 MsgReadIdx;
    UINT32 MsgWriteIdx;
    char   FwVersion[128];
} LAPIS_VPU_SYS_INIT_RESP;

typedef struct _LAPIS_VPU_OPEN_REQ {
    UINT32 Codec;              /* 1=AVC, 3=HEVC, 5=VP9, 7=AV1 */
    UINT32 Width;
    UINT32 Height;
    UINT32 ColorFormat;        /* 1=NV12 */
} LAPIS_VPU_OPEN_REQ;

typedef struct _LAPIS_VPU_OPEN_RESP {
    UINT32 SessionId;
    UINT32 Status;             /* 0 = OK */
    UINT32 MinOutBuffers;
    UINT32 Stride;
    UINT32 Scanlines;
} LAPIS_VPU_OPEN_RESP;

typedef struct _LAPIS_VPU_SESSION_ID_REQ {
    UINT32 SessionId;
} LAPIS_VPU_SESSION_ID_REQ;

typedef struct _LAPIS_VPU_QUEUE_BUF_REQ {
    UINT32 SessionId;
    UINT32 BufferType;         /* 1=BITSTREAM, 2=RAW */
    UINT32 BufferIndex;
    UINT32 Flags;
    UINT64 DeviceAddr;
    UINT32 BufferSize;
    UINT32 DataOffset;
    UINT32 DataSize;
    UINT32 HostHandle;
    UINT64 Timestamp;
} LAPIS_VPU_QUEUE_BUF_REQ;

/* Milestone 3: Followed immediately by DataSize bytes of Annex-B bitstream */
typedef struct _LAPIS_VPU_SUBMIT_HDR {
    UINT32 SessionId;
    UINT32 Flags;              /* HFI_BUF_HOST_FLAG_* */
    UINT32 DataSize;
    UINT32 Reserved;
    UINT64 Timestamp;          /* 100ns Media Foundation PTS */
} LAPIS_VPU_SUBMIT_HDR;

/* Milestone 3: Followed immediately by DataSize bytes of linear NV12 frame */
typedef struct _LAPIS_VPU_FRAME_HDR {
    UINT32 SessionId;
    UINT32 Status;             /* 0=FRAME_READY, 1=TRY_AGAIN, 2=EOS, 3=DRC, >=0x80000000=NTSTATUS */
    UINT32 Width;
    UINT32 Height;
    UINT32 Stride;
    UINT32 Scanlines;
    UINT32 DataSize;
    UINT32 Flags;
    UINT64 Timestamp;
} LAPIS_VPU_FRAME_HDR;

#define LAPIS_VPU_FRAME_READY     0u
#define LAPIS_VPU_FRAME_TRY_AGAIN 1u
#define LAPIS_VPU_FRAME_EOS       2u
#define LAPIS_VPU_FRAME_DRC       3u

#endif
