/* nt_api_table.c - NT API 符号注册表 (MS ABI 包装版)
 *
 * 驱动导入表解析到的函数名 -> ms_abi thunk -> SysV 实现.
 */
#include "wine_nt_ntapi.h"
#include "wine_nt_ntapi_table.h"
#include "wine_nt_msabi.h"
#include <stddef.h>

/* ---- ms_abi thunk 声明 ---- */
extern void __msabi_DbgPrint_thunk(void);   /* 汇编 thunk, 变参用 */
/* Rtl (7 个纯函数) */
WRAP2(wnti_RtlZeroMemory,       void, void *, size_t)
WRAP3(wnti_RtlCopyMemory,       void, void *, const void *, size_t)
WRAP3(wnti_RtlFillMemory,       void, void *, size_t, int)
WRAP3(wnti_RtlCompareMemory,    int,  const void *, const void *, size_t)
WRAP1(wnti_RtlStringLenA,       size_t, const char *)
WRAP2(wnti_RtlInitAnsiString,   void, ANSI_STRING *, const char *)
WRAP2(wnti_RtlInitUnicodeString,void, UNICODE_STRING *, const WCHAR *)
WRAP2(wnti_RtlAnsiToUnicode,    NTSTATUS, UNICODE_STRING *, ANSI_STRING *)
WRAP2(wnti_RtlUnicodeToAnsi,    NTSTATUS, ANSI_STRING *, UNICODE_STRING *)
WRAP1(wnti_RtlFreeAnsiString,   void, ANSI_STRING *)
WRAP1(wnti_RtlFreeUnicodeString,void, UNICODE_STRING *)

/* Ex (3) */
WRAP3(wnti_ExAllocatePoolWithTag, void *, ULONG, size_t, ULONG)
WRAP2(wnti_ExFreePoolWithTag,     void,  void *, ULONG)

/* Ke (14) */
WRAP1(wnti_KeInitializeSpinLock,   void,  void *)
WRAP2(wnti_KeAcquireSpinLock,      void,  void *, KIRQL *)
WRAP2(wnti_KeReleaseSpinLock,      void,  void *, KIRQL)
WRAP0(wnti_KeGetCurrentIrql,       KIRQL)
WRAP1(wnti_KeRaiseIrql,            KIRQL, KIRQL)
WRAP1(wnti_KeLowerIrql,            void,   KIRQL)
WRAP3(wnti_KeInitializeEvent,      void,   KEVENT *, int, int)
WRAP3(wnti_KeSetEvent,             void,   KEVENT *, KIRQL, BOOLEAN)
WRAP1(wnti_KeClearEvent,           void,   KEVENT *)
WRAP1(wnti_KeResetEvent,           void,   KEVENT *)
WRAP5(wnti_KeWaitForSingleObject,  NTSTATUS, void *, int, int, int, int64_t *)
WRAP3(wnti_KeDelayExecutionThread, NTSTATUS, int, BOOLEAN, int64_t *)

/* Mm (6) */
WRAP4(wnti_MmMapIoSpace,           NTSTATUS, PHYSICAL_ADDRESS, size_t, int, void **)
WRAP2(wnti_MmUnmapIoSpace,         void, void *, size_t)
WRAP1(wnti_MmGetPhysicalAddress,   PHYSICAL_ADDRESS, void *)
WRAP2(wnti_MmMapLockedPages,       void *, void *, int)
WRAP2(wnti_MmAllocateContiguousMemory, void *, size_t, PHYSICAL_ADDRESS)
WRAP1(wnti_MmFreeContiguousMemory, void, void *)

/* Hal (2) */
WRAP5(wnti_HalGetBusData, NTSTATUS, int, ULONG, ULONG, void *, ULONG)
WRAP5(wnti_HalSetBusData, NTSTATUS, int, ULONG, ULONG, void *, ULONG)

/* Io (3) */
WRAP7(wnti_IoCreateDevice, NTSTATUS, IO_DRIVER_OBJECT *, ULONG, ANSI_STRING *, ULONG, ULONG, int, IO_DEVICE_OBJECT **)
WRAP1(wnti_IoDeleteDevice, void, IO_DEVICE_OBJECT *)
WRAP2(wnti_IoCreateSymbolicLink, NTSTATUS, ANSI_STRING *, ANSI_STRING *)

/* IRP 生命周期 */
WRAP11(wnti_IoConnectInterrupt,     NTSTATUS, void **, void *, void *, void *, uint32_t, uint32_t *, uint32_t, uint32_t, int, uint64_t, int)
WRAP1(wnti_IoDisconnectInterrupt,   NTSTATUS, void *)
WRAP3(wnti_KeInitializeDpc,          void,    void *, void *, void *)
WRAP3(wnti_KeInsertQueueDpc,        void,    void *, void *, void *)
WRAP2(wnti_IoAllocateIrp,            void *, char, int)
WRAP1(wnti_IoFreeIrp,                 void,   void *)
WRAP1(wnti_IoGetCurrentIrpStackLocation, void *, void *)
WRAP2(wnti_IoCallDriver,             NTSTATUS, IO_DEVICE_OBJECT *, void *)
WRAP2(wnti_IoCompleteRequest,        void,   void *, char)

/* Nt 文件 API (App 侧) */
WRAP11(wnti_NtCreateFile,  NTSTATUS, void **, ULONG, void *, WNT_IO_STATUS_BLOCK *, int64_t *, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t)
WRAP9(wnti_NtReadFile,    NTSTATUS, void *, void *, void *, void *, WNT_IO_STATUS_BLOCK *, void *, uint32_t, int64_t *, uint32_t *)
WRAP9(wnti_NtWriteFile,   NTSTATUS, void *, void *, void *, void *, WNT_IO_STATUS_BLOCK *, void *, uint32_t, int64_t *, uint32_t *)
WRAP1(wnti_NtClose,       NTSTATUS, void *)
WRAP1(wnti_KeQuerySystemTime, void,  int64_t *)

/* ---- 注册表 ---- */
/* 显式声明: import_name -> thunk */
#define NT_API_N(dll, impname, thunk) { dll, impname, (void *)(thunk) }


struct nt_api_entry g_nt_api_table[] = {
    NT_API_N("ntoskrnl.exe", "DbgPrint", __msabi_DbgPrint_thunk),
    NT_API_N("ntoskrnl.exe", "RtlZeroMemory", w_wnti_RtlZeroMemory),
    NT_API_N("ntoskrnl.exe", "RtlCopyMemory", w_wnti_RtlCopyMemory),
    NT_API_N("ntoskrnl.exe", "RtlFillMemory", w_wnti_RtlFillMemory),
    NT_API_N("ntoskrnl.exe", "RtlCompareMemory", w_wnti_RtlCompareMemory),
    NT_API_N("ntoskrnl.exe", "RtlStringLenA", w_wnti_RtlStringLenA),
    NT_API_N("ntoskrnl.exe", "RtlInitAnsiString", w_wnti_RtlInitAnsiString),
    NT_API_N("ntoskrnl.exe", "RtlInitUnicodeString", w_wnti_RtlInitUnicodeString),
    NT_API_N("ntoskrnl.exe", "RtlAnsiToUnicode", w_wnti_RtlAnsiToUnicode),
    NT_API_N("ntoskrnl.exe", "RtlUnicodeToAnsi", w_wnti_RtlUnicodeToAnsi),
    NT_API_N("ntoskrnl.exe", "RtlFreeAnsiString", w_wnti_RtlFreeAnsiString),
    NT_API_N("ntoskrnl.exe", "RtlFreeUnicodeString", w_wnti_RtlFreeUnicodeString),
    NT_API_N("ntoskrnl.exe", "ExAllocatePoolWithTag", w_wnti_ExAllocatePoolWithTag),
    NT_API_N("ntoskrnl.exe", "ExFreePoolWithTag", w_wnti_ExFreePoolWithTag),
    NT_API_N("ntoskrnl.exe", "KeInitializeSpinLock", w_wnti_KeInitializeSpinLock),
    NT_API_N("ntoskrnl.exe", "KeAcquireSpinLock", w_wnti_KeAcquireSpinLock),
    NT_API_N("ntoskrnl.exe", "KeReleaseSpinLock", w_wnti_KeReleaseSpinLock),
    NT_API_N("ntoskrnl.exe", "KeGetCurrentIrql", w_wnti_KeGetCurrentIrql),
    NT_API_N("ntoskrnl.exe", "KeRaiseIrql", w_wnti_KeRaiseIrql),
    NT_API_N("ntoskrnl.exe", "KeLowerIrql", w_wnti_KeLowerIrql),
    NT_API_N("ntoskrnl.exe", "KeInitializeEvent", w_wnti_KeInitializeEvent),
    NT_API_N("ntoskrnl.exe", "KeSetEvent", w_wnti_KeSetEvent),
    NT_API_N("ntoskrnl.exe", "KeClearEvent", w_wnti_KeClearEvent),
    NT_API_N("ntoskrnl.exe", "KeResetEvent", w_wnti_KeResetEvent),
    NT_API_N("ntoskrnl.exe", "KeWaitForSingleObject", w_wnti_KeWaitForSingleObject),
    NT_API_N("ntoskrnl.exe", "KeDelayExecutionThread", w_wnti_KeDelayExecutionThread),
    NT_API_N("ntoskrnl.exe", "MmMapIoSpace", w_wnti_MmMapIoSpace),
    NT_API_N("ntoskrnl.exe", "MmUnmapIoSpace", w_wnti_MmUnmapIoSpace),
    NT_API_N("ntoskrnl.exe", "MmGetPhysicalAddress", w_wnti_MmGetPhysicalAddress),
    NT_API_N("ntoskrnl.exe", "MmMapLockedPages", w_wnti_MmMapLockedPages),
    NT_API_N("ntoskrnl.exe", "MmAllocateContiguousMemory", w_wnti_MmAllocateContiguousMemory),
    NT_API_N("ntoskrnl.exe", "MmFreeContiguousMemory", w_wnti_MmFreeContiguousMemory),
    NT_API_N("hal.dll", "HalGetBusData", w_wnti_HalGetBusData),
    NT_API_N("hal.dll", "HalSetBusData", w_wnti_HalSetBusData),
    NT_API_N("ntoskrnl.exe", "IoCreateDevice", w_wnti_IoCreateDevice),
    NT_API_N("ntoskrnl.exe", "IoDeleteDevice", w_wnti_IoDeleteDevice),
    NT_API_N("ntoskrnl.exe", "IoAllocateIrp", w_wnti_IoAllocateIrp),
    NT_API_N("ntoskrnl.exe", "IoFreeIrp", w_wnti_IoFreeIrp),
    NT_API_N("ntoskrnl.exe", "IoGetCurrentIrpStackLocation", w_wnti_IoGetCurrentIrpStackLocation),
    NT_API_N("ntoskrnl.exe", "IoCallDriver", w_wnti_IoCallDriver),
    NT_API_N("ntoskrnl.exe", "IoCompleteRequest", w_wnti_IoCompleteRequest),
    NT_API_N("ntoskrnl.exe", "IoConnectInterrupt", w_wnti_IoConnectInterrupt),
    NT_API_N("ntoskrnl.exe", "IoDisconnectInterrupt", w_wnti_IoDisconnectInterrupt),
    NT_API_N("ntoskrnl.exe", "KeInitializeDpc", w_wnti_KeInitializeDpc),
    NT_API_N("ntoskrnl.exe", "KeInsertQueueDpc", w_wnti_KeInsertQueueDpc),
    NT_API_N("ntdll.dll", "NtCreateFile", w_wnti_NtCreateFile),
    NT_API_N("ntdll.dll", "NtReadFile", w_wnti_NtReadFile),
    NT_API_N("ntdll.dll", "NtWriteFile", w_wnti_NtWriteFile),
    NT_API_N("ntdll.dll", "NtClose", w_wnti_NtClose),
    NT_API_N("ntoskrnl.exe", "KeQuerySystemTime", w_wnti_KeQuerySystemTime),
    NT_API_N("ntoskrnl.exe", "IoCreateSymbolicLink", w_wnti_IoCreateSymbolicLink),

    /* Debug (varargs -> asm MS->SysV thunk) */

    /* Rtl */
    /* Ex */
    /* Ke */
    /* Mm */
    /* Hal */
    /* Io */
    /* NULL */
    { NULL, NULL, NULL }
};

int g_nt_api_table_size = (int)(sizeof(g_nt_api_table)/sizeof(g_nt_api_table[0])) - 1;
