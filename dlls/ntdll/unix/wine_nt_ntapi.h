/* ntapi.h - NT 内核 API 用户态实现 (Wine 驱动运行时)
 *
 * 目标: 让 .sys 驱动作为普通 Ring-3 代码运行, 但看到的是 NT API 语义.
 * 后端分两类:
 *   A. 纯本地 (Rtl/Ke/Ex/Pool)  - 本地 C 实现, 零开销
 *   B. 需要特权 (Mm/IO 端口/MSR/PCI/中断) - 转发给 wine_ko_backend.ko
 *
 * 驱动通过 IAT 绑定到这里的函数 (等价于 Wine 的 kernel32 重写).
 */
#ifndef WINE_NT_NTAPI_H
#define WINE_NT_NTAPI_H

#include <stdint.h>
#include <stddef.h>

/* NT 内核 IO_STATUS_BLOCK (Status union + Information) - 独立于 wine 的 Win32 版 */
typedef struct _WNT_IO_STATUS_BLOCK {
    union { uint32_t Status; void *Pointer; };
    uint64_t Information;
} WNT_IO_STATUS_BLOCK;

/* ============ NT 基础类型 (含 wine 编译上下文: GNU17 允许同型 typedef 重定义) ============ */
typedef uint8_t  UCHAR;
typedef uint16_t USHORT;
typedef uint32_t ULONG;
typedef uint64_t ULONG64;
typedef int32_t  LONG;
typedef int64_t  LONGLONG;
typedef uint64_t ULONG_PTR;
typedef int64_t  LONG_PTR;
typedef uint8_t  BOOLEAN;
typedef uint16_t WCHAR;
typedef char     CHAR;
typedef uint64_t SIZE_T;
typedef LONG     NTSTATUS;
typedef ULONG    KIRQL;
typedef uint64_t KAFFINITY;
typedef uint64_t PHYSICAL_ADDRESS;

typedef void    *PVOID;
typedef const void *PCVOID;

#define NT_SUCCESS(s) (((NTSTATUS)(s)) >= 0)
#define STATUS_SUCCESS                0x00000000
#define STATUS_UNSUCCESSFUL           0xC0000001
#define STATUS_NOT_IMPLEMENTED         0xC0000002
#define STATUS_INVALID_PARAMETER      0xC000000D
#define STATUS_NO_MEMORY              0xC0000017
#define STATUS_ACCESS_VIOLATION       0xC0000005
#define STATUS_DEVICE_BUSY            0x80000011
#define STATUS_PENDING                0x00000103
#define STATUS_BUFFER_TOO_SMALL       0xC0000023
#define STATUS_CONFLICTING_ADDRESSES  0xC0000018
#define STATUS_NO_SUCH_FILE           0xC000000F
#define STATUS_NO_SUCH_DEVICE         0xC000000E
#define STATUS_CANT_WAIT              0xC00000D4
#define STATUS_TIMEOUT                0x00000102
#define STATUS_INTERRUPT_PENDING      0x00000201

#define NULL64 ((void *)0)

#ifndef __WINESRC__
/* ============ 列表/链表 ============ */
typedef struct _LIST_ENTRY {
    struct _LIST_ENTRY *Flink;
    struct _LIST_ENTRY *Blink;
} LIST_ENTRY, *PLIST_ENTRY;

static inline void InitializeListHead(PLIST_ENTRY ListHead)
{
    ListHead->Flink = ListHead->Blink = ListHead;
}

#endif  /* !__WINESRC__ (wine/list.h provides) */
/* ============ 字符串 ============ */


typedef struct _ANSI_STRING {
    USHORT Length;
    USHORT MaximumLength;
    char     *Buffer;
} ANSI_STRING, *PANSI_STRING;

typedef struct _UNICODE_STRING {
    USHORT Length;
    USHORT MaximumLength;
    WCHAR *Buffer;
} UNICODE_STRING, *PUNICODE_STRING;

#ifndef __WINESRC__
/* ============ 对象头 ============ */
#define OBJ_INHERIT              0x00000002
#define OBJ_PERMANENT           0x00000010
#define OBJ_EXCLUSIVE           0x00000020
#define OBJ_CASE_INSENSITIVE    0x00000040

typedef struct _OBJECT_ATTRIBUTES {
    ULONG Length;
    void *RootDirectory;
    PUNICODE_STRING ObjectName;
    ULONG Attributes;
    void *SecurityDescriptor;
    void *SecurityQualityOfService;
} OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;

#endif  /* !__WINESRC__ */

/* ============ IRQL ============ */
#define PASSIVE_LEVEL     0
#define APC_LEVEL         1
#define DISPATCH_LEVEL    2
#define CLOCK_LEVEL       13
#define IPI_LEVEL         14
#define HIGH_LEVEL        15

/* ============ KO 客户端句柄 ============ */
struct wine_ko;

/* 模块内全局: 由 loader 初始化 */
extern struct wine_ko *g_ko;

/* ============ 函数分类 ============ */

/* --- Rtl (本地) --- */
void   wnti_RtlZeroMemory(void *dst, size_t len);
void   wnti_RtlCopyMemory(void *dst, const void *src, size_t len);
void   wnti_RtlFillMemory(void *dst, size_t len, int val);
int    wnti_RtlCompareMemory(const void *a, const void *b, size_t len);
size_t wnti_RtlStringLenA(const char *s);
void   wnti_RtlInitAnsiString(PANSI_STRING s, const char *src);
void   wnti_RtlInitUnicodeString(PUNICODE_STRING s, const WCHAR *src);
NTSTATUS wnti_RtlAnsiToUnicode(PUNICODE_STRING dst, PANSI_STRING src);
NTSTATUS wnti_RtlUnicodeToAnsi(PANSI_STRING dst, PUNICODE_STRING src);
void   wnti_RtlFreeAnsiString(PANSI_STRING s);
void   wnti_RtlFreeUnicodeString(PUNICODE_STRING s);

/* --- Ex: 池 (本地 malloc + tag 统计) --- */
void *wnti_ExAllocatePoolWithTag(uint32_t pooltype, size_t size, uint32_t tag);
void  wnti_ExFreePoolWithTag(void *ptr, uint32_t tag);
#define ExAllocatePool(t, n) wnti_ExAllocatePoolWithTag(t, n, 'PooL')
void  wnti_ExDumpPoolStats(void);

/* --- Ke: 同步/虚拟 IRQL (本地) --- */
/* Windows KSPIN_LOCK 通常是内联在结构体中的 ULONG_PTR.
 * 我们在这里扩展成锁实现所需的实际结构 (见 ntapi_impl.c). */
struct _KSPIN_LOCK_IMPL;
typedef struct _KSPIN_LOCK { struct _KSPIN_LOCK_IMPL *impl; } KSPIN_LOCK;
typedef struct _KEVENT {
    volatile LONG signal_state;
    int           waiters;
    int           is_mutex;
} KEVENT;

void  wnti_KeInitializeSpinLock(PVOID lock);
void  wnti_KeAcquireSpinLock(PVOID lock, KIRQL *old_irql);
void  wnti_KeReleaseSpinLock(PVOID lock, KIRQL new_irql);
KIRQL wnti_KeGetCurrentIrql(void);
KIRQL wnti_KeRaiseIrql(KIRQL new_level);
void  wnti_KeLowerIrql(KIRQL new_level);

void  wnti_KeInitializeEvent(KEVENT *ev, int type, int state);
NTSTATUS wnti_KeWaitForSingleObject(void *obj, int reason, int mode, int alertable, int64_t *timeout);
void  wnti_KeSetEvent(KEVENT *ev, KIRQL increment, BOOLEAN wait);
void  wnti_KeClearEvent(KEVENT *ev);
void  wnti_KeResetEvent(KEVENT *ev);

/* 睡眠 */
NTSTATUS wnti_KeDelayExecutionThread(int mode, BOOLEAN alertable, int64_t *interval);

/* 打印 (本地 -> stderr) */
void wnti_DbgPrint(const char *fmt, ...);

/* ============ 需要 KO 后端的前向声明 ============ */
/* 实现在 mm.c / portio.c 中, 转 wine_ko_call */

NTSTATUS wnti_MmMapIoSpace(PHYSICAL_ADDRESS phys, size_t len, int cache_type, void **out_va);
void     wnti_MmUnmapIoSpace(void *va, size_t len);
PHYSICAL_ADDRESS wnti_MmGetPhysicalAddress(void *va);
void *wnti_MmMapLockedPages(void *mdl, int mode);
void *wnti_MmAllocateContiguousMemory(size_t len, PHYSICAL_ADDRESS highest);
void  wnti_MmFreeContiguousMemory(void *va);

NTSTATUS wnti_HalGetBusData(int type, ULONG bus, ULONG slot, void *buf, ULONG len);

/* ---- Io: 设备/符号链接 (本地对象管理器) ---- */
/* 最小 ABI 类型, 与驱动侧一致 */
typedef struct { int16_t Type; int16_t Size; void *DeviceObject; ULONG Flags;
                 void *DriverStart; ULONG DriverSize; void *DriverSection;
                 void *DriverExtension; ANSI_STRING DriverName;
                 void *HardwareDatabase; void *FastIoDispatch; void *DriverInit;
                 void *DriverStartIo; void *DriverUnload;
                 void *MajorFunction[28]; } IO_DRIVER_OBJECT;
typedef struct { int16_t Type; int16_t Size; void *DeviceExtension; ULONG Flags;
                 void *DriverObject; void *NextDevice; void *AttachedDevice;
                 void *CurrentIrp; void *Timer; ULONG Flags2; void *DeviceQueue;
                 ULONG AlignmentRequirement; } IO_DEVICE_OBJECT;
NTSTATUS wnti_IoCreateDevice(IO_DRIVER_OBJECT *drv, ULONG ext_size, ANSI_STRING *name, ULONG type,
                        ULONG chars, int exclusive, IO_DEVICE_OBJECT **out);
void     wnti_IoDeleteDevice(IO_DEVICE_OBJECT *dev);
NTSTATUS wnti_IoCreateSymbolicLink(ANSI_STRING *link, ANSI_STRING *target);

/* ---- IRP 生命周期 ---- */
void    *wnti_IoAllocateIrp(char stack_size, int charge_quota);
void     wnti_IoFreeIrp(void *p);
void    *wnti_IoGetCurrentIrpStackLocation(void *irp);
NTSTATUS wnti_IoCallDriver(IO_DEVICE_OBJECT *dev, void *irp);
void     wnti_IoCompleteRequest(void *irp, char boost);

/* ---- 中断 (ISR/DPC) ---- 实现在 wine_nt_irq.c */
NTSTATUS wnti_IoConnectInterrupt(void **out_int_obj, void *service_routine,
                                 void *service_context, void *spinlock,
                                 uint32_t vector, uint32_t *irql_active,
                                 uint32_t sync_irql, uint32_t mode,
                                 int share_vector, uint64_t cpu_mask,
                                 int floating_save);
NTSTATUS wnti_IoDisconnectInterrupt(void *int_obj);
void     wnti_KeInitializeDpc(void *dpc_obj, void *routine, void *context);
void     wnti_KeInsertQueueDpc(void *dpc_obj, void *arg1, void *arg2);

/* ---- 简易 Nt 文件 API (App 侧) ---- */
/* WNT_IO_STATUS_BLOCK 见 wine_nt_runtime.h / ntapi.h 头部 */
NTSTATUS wnti_NtCreateFile(void **handle, uint32_t access, void *obj_attr,
                      WNT_IO_STATUS_BLOCK *iosb, int64_t *alloc_size,
                      uint32_t attrs, uint32_t share, uint32_t disposition,
                      uint32_t options, void *ea, uint32_t ea_len);
NTSTATUS wnti_NtReadFile(void *handle, void *evt, void *apc, void *apc_ctx,
                    WNT_IO_STATUS_BLOCK *iosb, void *buf, uint32_t len,
                    int64_t *byte_offset, uint32_t *key);
NTSTATUS wnti_NtWriteFile(void *handle, void *evt, void *apc, void *apc_ctx,
                     WNT_IO_STATUS_BLOCK *iosb, void *buf, uint32_t len,
                     int64_t *byte_offset, uint32_t *key);
NTSTATUS wnti_NtClose(void *handle);
void     wnti_KeQuerySystemTime(int64_t *time);
NTSTATUS wnti_HalSetBusData(int type, ULONG bus, ULONG slot, void *buf, ULONG len);
ULONG  wnti_ReadPortUchar(void *port);
void   wnti_WritePortUchar(void *port, UCHAR val);
ULONG  wnti_ReadPortUlong(void *port);
void   wnti_WritePortUlong(void *port, ULONG val);
uint64_t wnti_ReadMsrSafe(uint32_t msr, NTSTATUS *status);
void   wnti_WriteMsrSafe(uint32_t msr, uint64_t val, NTSTATUS *status);

#endif /* WINE_NT_NTAPI_H */