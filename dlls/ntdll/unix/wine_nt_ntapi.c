/* ntapi_impl.c - NT API Ring 3 实现 (兼容层核心)
 *
 * 分层策略:
 *   [PURE]  纯本地 C 实现 (Rtl/Ex/Ke 等) - 两种模式都能工作
 *   [KO]    需要特权 (Mm/端口/MSR/PCI/中断) - 转发给 wine_ko_backend.ko
 *   [STUB]  KO 不可用时的降级 stub: 不崩溃, 返回 NTSTATUS 让驱动优雅失败
 *
 * 编译: gcc -c ntapi_impl.c -I ../shared -o ntapi_impl.o
 */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <unistd.h>
#include <time.h>
#include <pthread.h>
#include "wine_nt_ntapi.h"
#include "wine_nt_ko_client.h"
#include "wine_nt_ko.h"
#include "wine_nt_log.h"

/* =========================================================
 * 全局状态
 * ========================================================= */
struct wine_ko *g_ko = NULL;

/* =========================================================
 * [PURE] Rtl - 字符串/内存
 * ========================================================= */
void wnti_RtlZeroMemory(void *dst, size_t len)    { memset(dst, 0, len); }
void wnti_RtlCopyMemory(void *dst, const void *src, size_t len) { memmove(dst, src, len); }
void wnti_RtlFillMemory(void *dst, size_t len, int val) { memset(dst, val, len); }

int wnti_RtlCompareMemory(const void *a, const void *b, size_t len)
{
    const unsigned char *pa = a, *pb = b;
    size_t i;
    for (i = 0; i < len; i++) {
        if (pa[i] != pb[i])
            return (int)i + 1;
    }
    return 0;
}

size_t wnti_RtlStringLenA(const char *s) { return strlen(s); }

static void mb_to_unicode(const char *src, WCHAR *dst, size_t dst_wchars)
{
    size_t i;
    for (i = 0; src[i] && i < dst_wchars - 1; i++)
        dst[i] = (unsigned char)src[i];
    dst[i] = 0;
}

void wnti_RtlInitAnsiString(PANSI_STRING s, const char *src)
{
    size_t len = src ? strlen(src) : 0;
    s->Length = (USHORT)len;
    s->MaximumLength = (USHORT)(len + 1);
    s->Buffer = (char *)src;
}

void wnti_RtlInitUnicodeString(PUNICODE_STRING s, const WCHAR *src)
{
    size_t len = 0;
    if (src) { while (src[len]) len++; }
    s->Length = (USHORT)(len * sizeof(WCHAR));
    s->MaximumLength = (USHORT)((len + 1) * sizeof(WCHAR));
    s->Buffer = (WCHAR *)src;
}

NTSTATUS wnti_RtlAnsiToUnicode(PUNICODE_STRING dst, PANSI_STRING src)
{
    if (!dst || !src || !src->Buffer)
        return STATUS_INVALID_PARAMETER;
    if (dst->MaximumLength < src->Length * sizeof(WCHAR))
        return STATUS_BUFFER_TOO_SMALL;
    mb_to_unicode(src->Buffer, dst->Buffer, dst->MaximumLength / sizeof(WCHAR));
    dst->Length = (USHORT)(src->Length * sizeof(WCHAR));
    return STATUS_SUCCESS;
}

NTSTATUS wnti_RtlUnicodeToAnsi(PANSI_STRING dst, PUNICODE_STRING src)
{
    size_t i, n;
    if (!dst || !src || !src->Buffer)
        return STATUS_INVALID_PARAMETER;
    n = src->Length / sizeof(WCHAR);
    if (dst->MaximumLength < n + 1)
        return STATUS_BUFFER_TOO_SMALL;
    for (i = 0; i < n; i++)
        dst->Buffer[i] = (char)(src->Buffer[i] & 0xFF);
    dst->Buffer[n] = 0;
    dst->Length = (USHORT)n;
    return STATUS_SUCCESS;
}

void wnti_RtlFreeAnsiString(PANSI_STRING s)    { if (s && s->Buffer) { free(s->Buffer); s->Buffer = NULL; } }
void wnti_RtlFreeUnicodeString(PUNICODE_STRING s) { if (s && s->Buffer) { free(s->Buffer); s->Buffer = NULL; } }

/* =========================================================
 * [PURE] Ex - 池分配 (malloc + tag 统计)
 * ========================================================= */
struct pool_tag_stat { uint32_t tag; size_t count; size_t bytes; };
static struct pool_tag_stat g_pool_stats[64];
static int g_pool_stats_n;
static pthread_mutex_t g_pool_lock = PTHREAD_MUTEX_INITIALIZER;

void *wnti_ExAllocatePoolWithTag(uint32_t pooltype, size_t size, uint32_t tag)
{
    (void)pooltype;
    void *p = malloc(size);
    if (!p) return NULL;
    pthread_mutex_lock(&g_pool_lock);
    for (int i = 0; i < g_pool_stats_n; i++) {
        if (g_pool_stats[i].tag == tag) {
            g_pool_stats[i].count++;
            g_pool_stats[i].bytes += size;
            goto out;
        }
    }
    if (g_pool_stats_n < 64) {
        g_pool_stats[g_pool_stats_n].tag = tag;
        g_pool_stats[g_pool_stats_n].count = 1;
        g_pool_stats[g_pool_stats_n].bytes = size;
        g_pool_stats_n++;
    }
out:
    pthread_mutex_unlock(&g_pool_lock);
    return p;
}

void wnti_ExFreePoolWithTag(void *ptr, uint32_t tag)
{
    pthread_mutex_lock(&g_pool_lock);
    for (int i = 0; i < g_pool_stats_n; i++) {
        if (g_pool_stats[i].tag == tag) {
            if (g_pool_stats[i].count) g_pool_stats[i].count--;
            break;
        }
    }
    pthread_mutex_unlock(&g_pool_lock);
    free(ptr);
}

void wnti_ExDumpPoolStats(void)
{
    pthread_mutex_lock(&g_pool_lock);
    printf("=== Pool tag stats ===\n");
    for (int i = 0; i < g_pool_stats_n; i++) {
        printf("  tag=%c%c%c%c  allocations=%zu  bytes=%zu\n",
               (char)(g_pool_stats[i].tag & 0xFF),
               (char)((g_pool_stats[i].tag >> 8) & 0xFF),
               (char)((g_pool_stats[i].tag >> 16) & 0xFF),
               (char)((g_pool_stats[i].tag >> 24) & 0xFF),
               g_pool_stats[i].count, g_pool_stats[i].bytes);
    }
    pthread_mutex_unlock(&g_pool_lock);
}

/* =========================================================
 * [PURE] Ke - 同步 + 虚拟 IRQL
 * ========================================================= */
static __thread KIRQL g_current_irql = PASSIVE_LEVEL;

KIRQL wnti_KeGetCurrentIrql(void) { return g_current_irql; }
KIRQL wnti_KeRaiseIrql(KIRQL new_level)
{
    KIRQL old = g_current_irql;
    if (new_level > g_current_irql)
        g_current_irql = new_level;
    return old;
}
void wnti_KeLowerIrql(KIRQL new_level)
{
    g_current_irql = new_level;
}

/* 自旋锁 -> pthread_mutex (用户态等价语义).
 * Windows KSPIN_LOCK 在驱动里通常是内联在结构体中的一个 ULONG_PTR.
 * 我们把它作为 pointer 用, 首次 acquire 时惰性初始化. */
struct ke_spinlock { pthread_mutex_t m; int initialized; };

static int ke_spin_ensure(struct ke_spinlock *s)
{
    if (!s->initialized) {
        pthread_mutex_init(&s->m, NULL);
        s->initialized = 1;
    }
    return 0;
}

void wnti_KeInitializeSpinLock(PVOID lock)
{
    struct ke_spinlock *s = (struct ke_spinlock *)lock;
    if (!s) return;
    pthread_mutex_init(&s->m, NULL);
    s->initialized = 1;
}

void wnti_KeAcquireSpinLock(PVOID lock, KIRQL *old_irql)
{
    struct ke_spinlock *s = (struct ke_spinlock *)lock;
    if (old_irql) *old_irql = wnti_KeRaiseIrql(DISPATCH_LEVEL);
    if (s) {
        if (!s->initialized) ke_spin_ensure(s);
        pthread_mutex_lock(&s->m);
    }
}

void wnti_KeReleaseSpinLock(PVOID lock, KIRQL new_irql)
{
    struct ke_spinlock *s = (struct ke_spinlock *)lock;
    if (s && s->initialized) pthread_mutex_unlock(&s->m);
    if (new_irql != 0xFF) wnti_KeLowerIrql(new_irql);
}

/* 事件等待者注册表: KEVENT 结构体内部没有 condvar 空间 */
struct ke_waiter {
    KEVENT *ev;
    pthread_cond_t cv;
    int done;
    struct ke_waiter *next;
};
static struct ke_waiter *g_waiter_head;
static pthread_mutex_t g_waiter_lock = PTHREAD_MUTEX_INITIALIZER;

void wnti_KeInitializeEvent(KEVENT *ev, int type, int state)
{
    ev->signal_state = state ? 1 : 0;
    ev->waiters = 0;
    ev->is_mutex = type;   /* 0=SynchronizationEvent, 1=NotificationEvent */
}

void wnti_KeSetEvent(KEVENT *ev, KIRQL increment, BOOLEAN wait)
{
    (void)increment; (void)wait;
    ev->signal_state = 1;

    pthread_mutex_lock(&g_waiter_lock);
    for (struct ke_waiter *w = g_waiter_head; w; w = w->next) {
        if (w->ev == ev && !ev->is_mutex)
            pthread_cond_broadcast(&w->cv);
    }
    pthread_mutex_unlock(&g_waiter_lock);
}
void wnti_KeClearEvent(KEVENT *ev) { ev->signal_state = 0; }
void wnti_KeResetEvent(KEVENT *ev)  { ev->signal_state = 0; }

NTSTATUS wnti_KeWaitForSingleObject(void *obj, int reason, int mode, int alertable, int64_t *timeout)
{
    KEVENT *ev = (KEVENT *)obj;
    (void)reason; (void)mode; (void)alertable;

    if (ev->signal_state) {
        if (ev->is_mutex) { ev->signal_state = 0; ev->waiters++; }
        return STATUS_SUCCESS;
    }

    if (timeout && *timeout == 0)
        return STATUS_PENDING;

    struct ke_waiter w;
    w.ev = ev;
    w.done = 0;
    w.next = NULL;
    pthread_cond_init(&w.cv, NULL);

    pthread_mutex_lock(&g_waiter_lock);
    w.next = g_waiter_head;
    g_waiter_head = &w;
    ev->waiters++;
    pthread_mutex_unlock(&g_waiter_lock);

    while (!ev->signal_state) {
        pthread_mutex_lock(&g_waiter_lock);
        pthread_cond_wait(&w.cv, &g_waiter_lock);
        pthread_mutex_unlock(&g_waiter_lock);
    }

    pthread_mutex_lock(&g_waiter_lock);
    struct ke_waiter **pp = &g_waiter_head;
    while (*pp) {
        if (*pp == &w) { *pp = w.next; break; }
        pp = &(*pp)->next;
    }
    ev->waiters--;
    pthread_mutex_unlock(&g_waiter_lock);
    pthread_cond_destroy(&w.cv);

    if (ev->is_mutex) ev->signal_state = 0;  /* auto-clear sync event */
    return STATUS_SUCCESS;
}

NTSTATUS wnti_KeDelayExecutionThread(int mode, BOOLEAN alertable, int64_t *interval)
{
    (void)mode; (void)alertable;
    if (interval) {
        int64_t usec = (*interval) / 10;   /* 100ns -> us */
        if (usec > 0) usleep((useconds_t)usec);
    }
    return STATUS_SUCCESS;
}

void wnti_DbgPrint(const char *fmt, ...)
{
    /* 驱动的 DbgPrint 只在 FULL 级输出 (这是驱动自己的 debug 输出, 不是我们的诊断).
     * level 0 (默认): 完全静默, 驱动日志不泄漏. */
    if ((int)g_wnt_log_level < WNT_LOG_FULL)
        return;
    va_list ap;
    va_start(ap, fmt);
    fputs("[nt] ", stderr);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fflush(stderr);
}

/* =========================================================
 * [KO] Mm - 内存映射 (需要 KO 物理页)
 * ========================================================= */
NTSTATUS wnti_MmMapIoSpace(PHYSICAL_ADDRESS phys, size_t len, int cache_type, void **out_va)
{
    (void)cache_type;
    if (!wine_nt_ko_probe() || !out_va)
        return STATUS_NOT_IMPLEMENTED;   /* RING3 降级: 无 KO */
    int rc = wine_nt_ko_map_io((uint64_t)phys, len, out_va);
    return rc == 0 ? STATUS_SUCCESS : STATUS_NOT_IMPLEMENTED;
}
void wnti_MmUnmapIoSpace(void *va, size_t len) { if (va) wine_nt_ko_unmap_io(va, len); }
PHYSICAL_ADDRESS wnti_MmGetPhysicalAddress(void *va)
{
    if (!wine_nt_ko_probe()) return 0;
    return (PHYSICAL_ADDRESS)wine_nt_ko_gpa_of(va);
}
void *wnti_MmMapLockedPages(void *mdl, int mode) { (void)mdl; (void)mode; return NULL; }
void *wnti_MmAllocateContiguousMemory(size_t len, PHYSICAL_ADDRESS highest)
{
    (void)len; (void)highest;
    return NULL;   /* 物理连续内存需要 KO */
}
void wnti_MmFreeContiguousMemory(void *va) { (void)va; }

/* =========================================================
 * [KO] 端口 I/O / MSR / PCI
 * ========================================================= */
ULONG wnti_ReadPortUchar(void *port)
{
    uint32_t val = 0xFF;   /* 未应答设备仿真 */
    if (wine_nt_ko_probe())
        wine_nt_ko_read_port((uint16_t)(uintptr_t)port, 1, &val);
    return val;
}
void wnti_WritePortUchar(void *port, UCHAR val)
{
    if (wine_nt_ko_probe())
        wine_nt_ko_write_port((uint16_t)(uintptr_t)port, 1, (uint32_t)val);
}
ULONG wnti_ReadPortUlong(void *port)
{
    uint32_t val = 0xFFFFFFFF;
    if (wine_nt_ko_probe())
        wine_nt_ko_read_port((uint16_t)(uintptr_t)port, 4, &val);
    return val;
}
void wnti_WritePortUlong(void *port, ULONG val)
{
    if (wine_nt_ko_probe())
        wine_nt_ko_write_port((uint16_t)(uintptr_t)port, 4, (uint32_t)val);
}

uint64_t wnti_ReadMsrSafe(uint32_t msr, NTSTATUS *status)
{
    uint64_t val = 0;
    int rc = wine_nt_ko_probe() ? wine_nt_ko_rdmsr(msr, &val) : -ENODEV;
    if (status) *status = (rc == 0) ? STATUS_SUCCESS : STATUS_NOT_IMPLEMENTED;
    return val;
}
void wnti_WriteMsrSafe(uint32_t msr, uint64_t val, NTSTATUS *status)
{
    int rc = wine_nt_ko_probe() ? wine_nt_ko_wrmsr(msr, val) : -ENODEV;
    if (status) *status = (rc == 0) ? STATUS_SUCCESS : STATUS_NOT_IMPLEMENTED;
}

NTSTATUS wnti_HalGetBusData(int type, ULONG bus, ULONG slot, void *buf, ULONG len)
{
    if (type != 1 /*PCIBus*/ || !wine_nt_ko_probe() || !buf || len > 8)
        return 0;   /* 无数据 / 非 PCI */
    ULONG dev = (slot >> 3) & 0x1F, fn = slot & 7;
    uint64_t cfg = 0;
    if (wine_nt_ko_pci_read_cfg(bus, dev, fn, 0, 8, &cfg) != 0)
        return 0;
    memcpy(buf, &cfg, len < 8 ? len : 8);
    return len < 8 ? len : 8;
}
NTSTATUS wnti_HalSetBusData(int type, ULONG bus, ULONG slot, void *buf, ULONG len)
{
    (void)type; (void)bus; (void)slot; (void)buf; (void)len;
    return STATUS_NOT_IMPLEMENTED;
}
/* =========================================================
 * [PURE] Io - 对象管理器 + 设备栈 (最小实现)
 *   wnti_IoCreateDevice / wnti_IoDeleteDevice / wnti_IoCreateSymbolicLink
 * 与驱动侧的最小 ABI 匹配 (见 hello_sys.c).
 * ========================================================= */
#define IO_MAX_DEVICES 32
#define IO_MAX_DRIVERS 8

struct io_drv_ent { int in_use; IO_DRIVER_OBJECT *obj; };
struct io_dev_ent { int in_use; IO_DEVICE_OBJECT *obj; };

static struct io_drv_ent g_io_drivers[IO_MAX_DRIVERS];
static struct io_dev_ent g_io_devices[IO_MAX_DEVICES];
static pthread_mutex_t g_io_lock = PTHREAD_MUTEX_INITIALIZER;

static int io_drv_register(IO_DRIVER_OBJECT *d)
{
    pthread_mutex_lock(&g_io_lock);
    int slot = -1;
    for (int i = 0; i < IO_MAX_DRIVERS; i++)
        if (!g_io_drivers[i].in_use) { slot = i; break; }
    if (slot < 0) { pthread_mutex_unlock(&g_io_lock); return -1; }
    g_io_drivers[slot].in_use = 1;
    g_io_drivers[slot].obj = d;
    pthread_mutex_unlock(&g_io_lock);
    return slot;
}

NTSTATUS wnti_IoCreateDevice(IO_DRIVER_OBJECT *drv, ULONG ext_size,
                         ANSI_STRING *name, ULONG type, ULONG chars,
                         int exclusive, IO_DEVICE_OBJECT **out)
{
    (void)name; (void)type; (void)chars; (void)exclusive;

    if (!drv || !out)
        return STATUS_INVALID_PARAMETER;

    pthread_mutex_lock(&g_io_lock);
    int slot = -1;
    for (int i = 0; i < IO_MAX_DEVICES; i++)
        if (!g_io_devices[i].in_use) { slot = i; break; }
    if (slot < 0) { pthread_mutex_unlock(&g_io_lock); return STATUS_NO_MEMORY; }
    g_io_devices[slot].in_use = 1;
    pthread_mutex_unlock(&g_io_lock);

    IO_DEVICE_OBJECT *dev = calloc(1, sizeof(*dev));
    if (!dev) {
        pthread_mutex_lock(&g_io_lock);
        g_io_devices[slot].in_use = 0;
        pthread_mutex_unlock(&g_io_lock);
        return STATUS_NO_MEMORY;
    }

    dev->Type = 3;                 /* DEVICE_OBJECT */
    dev->Size = sizeof(*dev);
    dev->DriverObject = drv;
    dev->DeviceExtension = ext_size ? calloc(1, ext_size) : NULL;
    dev->Flags = 0;

    g_io_devices[slot].obj = dev;

    /* 挂到 driver 的 DeviceObject 链表 (简化: 单设备) */
    drv->DeviceObject = dev;

    *out = dev;
    wnti_DbgPrint("wnti_IoCreateDevice -> dev=%p ext=%lu\n", (void*)dev,
             (unsigned long)ext_size);
    return STATUS_SUCCESS;
}

void wnti_IoDeleteDevice(IO_DEVICE_OBJECT *dev)
{
    if (!dev) return;
    pthread_mutex_lock(&g_io_lock);
    for (int i = 0; i < IO_MAX_DEVICES; i++) {
        if (g_io_devices[i].in_use && g_io_devices[i].obj == dev) {
            g_io_devices[i].in_use = 0;
            g_io_devices[i].obj = NULL;
            free(dev->DeviceExtension);
            free(dev);
            break;
        }
    }
    pthread_mutex_unlock(&g_io_lock);
}

NTSTATUS wnti_IoCreateSymbolicLink(ANSI_STRING *link, ANSI_STRING *target)
{
    (void)link; (void)target;
    /* 符号链接表 - 后续接对象管理器命名空间树, 现在记录即可 */
    wnti_DbgPrint("wnti_IoCreateSymbolicLink (stub: link recorded)\n");
    return STATUS_SUCCESS;
}

void IoRegisterDriver(IO_DRIVER_OBJECT *d) { io_drv_register(d); }


/* =========================================================
 * [PURE] Io - IRP 生命周期管理
 *   wnti_IoAllocateIrp / wnti_IoCallDriver / wnti_IoCompleteRequest / wnti_IoFreeIrp
 *   IoCreateFile / wnti_NtReadFile (供测试模拟 App 访问)
 *
 * 驱动侧 ABI (见 hello_sys.c): IRP 内 UserBuffer/IoStatus.
 * MS x64 下驱动通过 IAT 调这些, thunk 已处理 ABI.
 * ========================================================= */

/* ---- IRP (与 hello_sys.c 完全一致) ---- */
/* WNT_IO_STATUS_BLOCK 用 ntapi.h 的 WNT_IO_STATUS_BLOCK */
#define WNT_IO_STATUS_BLOCK WNT_IO_STATUS_BLOCK

typedef struct {
    int16_t Type;
    uint16_t Size;
    void *MdlAddress;
    ULONG Flags;
    void *AssociatedIrp;
    void *ThreadListEntry;
    WNT_IO_STATUS_BLOCK IoStatus;
    char RequestorMode;
    char PendingReturned;
    char StackCount;
    char CurrentLocation;
    char Pending;
    void *UserIosb;
    void *UserEvent;
    char *ApcEnvironmentStack[7];
    void *CompletionEvent;
    void *UserBuffer;
    void *TailOverlay;
} NT_IRP;

#define IO_NO_INCREMENT  0
#define IO_DISK_INCREMENT 1
#define IO_SERIAL_INCREMENT 2
#define IO_SOUND_INCREMENT 3
#define IO_VIDEO_INCREMENT 4
#define IO_NETWORK_INCREMENT 5

#define IRP_NOCACHE           0x00000001
#define IRP_PAGING_IO         0x00000002
#define IRP_MOUNT_COMPLETION  0x00000004
#define IRP_SYNCHRONOUS_API   0x00000008
#define IRP_BUFFERED_IO       0x00000010
#define IRP_UNBUFFERED_IO     0x00000020
#define IRP_CLOSE_OPERATION   0x00000040
#define IRP_DEFER_IO_COMPLETION 0x00008000

/* IRP major/minor + IO_STACK_LOCATION */
#define IRP_MJ_CREATE                   0x00
#define IRP_MJ_CREATE_NAMED_PIPE        0x01
#define IRP_MJ_CLOSE                    0x02
#define IRP_MJ_READ                     0x03
#define IRP_MJ_WRITE                    0x04
#define IRP_MJ_QUERY_INFORMATION        0x05
#define IRP_MJ_SET_INFORMATION          0x06
#define IRP_MJ_QUERY_EA                 0x07
#define IRP_MJ_SET_EA                   0x08
#define IRP_MJ_FLUSH_BUFFERS            0x09
#define IRP_MJ_QUERY_VOLUME_INFORMATION 0x0a
#define IRP_MJ_SET_VOLUME_INFORMATION   0x0b
#define IRP_MJ_DIRECTORY_CONTROL        0x0c
#define IRP_MJ_FILE_SYSTEM_CONTROL      0x0d
#define IRP_MJ_DEVICE_CONTROL           0x0e
#define IRP_MJ_INTERNAL_DEVICE_CONTROL  0x0f
#define IRP_MJ_SHUTDOWN                 0x10
#define IRP_MJ_LOCK_CONTROL             0x11
#define IRP_MJ_CLEANUP                  0x12
#define IRP_MJ_CREATE_MAILSLOT          0x13
#define IRP_MJ_QUERY_SECURITY           0x14
#define IRP_MJ_SET_SECURITY             0x15
#define IRP_MJ_POWER                    0x16
#define IRP_MJ_SYSTEM_CONTROL           0x17
#define IRP_MJ_DEVICE_CHANGE            0x18
#define IRP_MJ_QUERY_QUOTA              0x19
#define IRP_MJ_PNP                      0x1a
#define IRP_MJ_MAXIMUM_FUNCTION         0x1b

typedef struct {
    UCHAR MajorFunction;
    UCHAR MinorFunction;
    UCHAR Flags;
    UCHAR Control;
    union {
        struct { ULONG OutputBufferLength; ULONG InputBufferLength; ULONG IoControlCode; } DeviceIoControl;
        struct { ULONG Length; ULONG Key; ULONG ByteOffset; } Read;
        struct { ULONG Length; ULONG Key; ULONG ByteOffset; } Write;
    } Parameters;
    void *DeviceObject;
    void *FileObject;
    NTSTATUS (*CompletionRoutine)(void *dev, void *irp, void *ctx);
    void *Context;
} IO_STACK_LOCATION;

/* 极简 IO_STACK_LOCATION: 驱动 hello_sys 不用, 但 IRP 需带一个 slot 让 dispatch 用 */
#define IO_STACK_SIZE 4

/* ---- IRP 分配池 ---- */
#define IRP_POOL_SIZE 256
static NT_IRP g_irp_pool[IRP_POOL_SIZE];
static IO_STACK_LOCATION g_irp_stack[IRP_POOL_SIZE][IO_STACK_SIZE];
static int g_irp_used[IRP_POOL_SIZE];
static pthread_mutex_t g_irp_lock = PTHREAD_MUTEX_INITIALIZER;

static int irp_pool_alloc(void)
{
    int slot = -1;
    pthread_mutex_lock(&g_irp_lock);
    for (int i = 0; i < IRP_POOL_SIZE; i++) {
        if (!g_irp_used[i]) { g_irp_used[i] = 1; slot = i; break; }
    }
    pthread_mutex_unlock(&g_irp_lock);
    if (slot < 0) return -1;

    NT_IRP *irp = &g_irp_pool[slot];
    memset(irp, 0, sizeof(*irp));
    irp->Type = 6;             /* IRP */
    irp->Size = sizeof(NT_IRP);
    irp->StackCount = IO_STACK_SIZE;
    irp->CurrentLocation = IO_STACK_SIZE;
    irp->IoStatus.Status = STATUS_PENDING;
    return slot;
}

static void irp_pool_free(int slot)
{
    if (slot < 0 || slot >= IRP_POOL_SIZE) return;
    pthread_mutex_lock(&g_irp_lock);
    g_irp_used[slot] = 0;
    pthread_mutex_unlock(&g_irp_lock);
}

/* wnti_IoAllocateIrp: MS ABI thunk 传入 StackSize + ChargeQuota */
void *wnti_IoAllocateIrp(char stack_size, int charge_quota)
{
    (void)stack_size; (void)charge_quota;
    int slot = irp_pool_alloc();
    if (slot < 0) return NULL;
    return &g_irp_pool[slot];
}

/* wnti_IoFreeIrp */
void wnti_IoFreeIrp(void *p)
{
    if (!p) return;
    for (int i = 0; i < IRP_POOL_SIZE; i++) {
        if (&g_irp_pool[i] == p) { irp_pool_free(i); return; }
    }
}

/* wnti_IoGetCurrentIrpStackLocation */
void *wnti_IoGetCurrentIrpStackLocation(void *p)
{
    NT_IRP *irp = (NT_IRP *)p;
    if (!irp) return NULL;
    for (int i = 0; i < IRP_POOL_SIZE; i++) {
        if (&g_irp_pool[i] == irp) {
            int loc = (int)irp->CurrentLocation - 1;
            if (loc < 0 || loc >= IO_STACK_SIZE) loc = 0;
            return &g_irp_stack[i][loc];
        }
    }
    return NULL;
}

/* wnti_IoCallDriver: 从 DeviceObject 找到 DriverObject, 调对应 MajorFunction */
NTSTATUS wnti_IoCallDriver(IO_DEVICE_OBJECT *dev, void *irp_p)
{
    NT_IRP *irp = (NT_IRP *)irp_p;
    if (!dev || !irp) return STATUS_INVALID_PARAMETER;

    /* 定位 IRP 在池中的 slot, 取调用方设置的栈顶位置 */
    int slot = -1;
    for (int i = 0; i < IRP_POOL_SIZE; i++)
        if (&g_irp_pool[i] == irp) { slot = i; break; }
    if (slot < 0) return STATUS_INVALID_PARAMETER;

    /* 调用方 (wnti_NtReadFile/wnti_NtWriteFile) 总是在栈顶 [IO_STACK_SIZE-1] 设置 */
    IO_STACK_LOCATION *sl = &g_irp_stack[slot][IO_STACK_SIZE - 1];

    sl->DeviceObject = dev;
    sl->FileObject  = NULL;

    IO_DRIVER_OBJECT *drv = (IO_DRIVER_OBJECT *)dev->DriverObject;
    if (!drv) return STATUS_INVALID_PARAMETER;

    UCHAR mj = sl->MajorFunction;
    if (mj > IRP_MJ_MAXIMUM_FUNCTION)
        return STATUS_INVALID_PARAMETER;

    typedef NTSTATUS (*dispatch_fn)(void *, void *) __attribute__((ms_abi));
    dispatch_fn fn = (dispatch_fn)drv->MajorFunction[mj];

    wnti_DbgPrint("wnti_IoCallDriver: dev=%p MJ=%u fn=%p\n", (void*)dev, mj, (void*)fn);
    if (!fn)
        return STATUS_NOT_IMPLEMENTED;

    /* 驱动的 dispatch 是 MS ABI 原生 code */
    return fn((void *)dev, (void *)irp);
}

/* wnti_IoCompleteRequest */
void wnti_IoCompleteRequest(void *irp_p, char priority_boost)
{
    NT_IRP *irp = (NT_IRP *)irp_p;
    (void)priority_boost;
    if (!irp) return;
    if (irp->UserEvent) {
        KEVENT *ev = (KEVENT *)irp->UserEvent;
        ev->signal_state = 1;
    }
    wnti_DbgPrint("wnti_IoCompleteRequest: status=0x%x info=%llu\n",
             (unsigned)irp->IoStatus.Status,
             (unsigned long long)irp->IoStatus.Information);
}

/* ---- 极简 wnti_NtReadFile / wnti_NtWriteFile (模拟 App 访问设备) ---- */
NTSTATUS wnti_NtReadFile(void *handle, void *evt, void *apc, void *apc_ctx,
                    WNT_IO_STATUS_BLOCK *iosb, void *buf, ULONG len,
                    int64_t *byte_offset, ULONG *key)
{
    (void)handle; (void)evt; (void)apc; (void)apc_ctx;
    (void)byte_offset; (void)key;

    IO_DEVICE_OBJECT *dev = NULL;
    if (handle) {
        for (int i = 0; i < IO_MAX_DEVICES; i++)
            if (g_io_devices[i].in_use && g_io_devices[i].obj == handle)
                dev = g_io_devices[i].obj;
    }
    if (!dev) {
        if (iosb) iosb->Status = STATUS_INVALID_PARAMETER;
        return STATUS_INVALID_PARAMETER;
    }

    int slot = irp_pool_alloc();
    if (slot < 0) {
        if (iosb) iosb->Status = STATUS_NO_MEMORY;
        return STATUS_NO_MEMORY;
    }
    NT_IRP *irp = &g_irp_pool[slot];
    irp->UserBuffer = buf;
    irp->Flags = IRP_BUFFERED_IO;
    IO_STACK_LOCATION *sl = &g_irp_stack[slot][IO_STACK_SIZE - 1];
    memset(sl, 0, sizeof(*sl));
    sl->MajorFunction = IRP_MJ_READ;
    sl->Parameters.Read.Length = len;
    sl->Parameters.Read.ByteOffset = 0;

    NTSTATUS st = wnti_IoCallDriver(dev, irp);

    if (iosb) {
        iosb->Status = irp->IoStatus.Status;
        iosb->Information = irp->IoStatus.Information;
    }
    irp_pool_free(slot);
    return st;
}

NTSTATUS wnti_NtWriteFile(void *handle, void *evt, void *apc, void *apc_ctx,
                     WNT_IO_STATUS_BLOCK *iosb, void *buf, ULONG len,
                     int64_t *byte_offset, ULONG *key)
{
    (void)evt; (void)apc; (void)apc_ctx; (void)byte_offset; (void)key;
    IO_DEVICE_OBJECT *dev = NULL;
    if (handle) {
        for (int i = 0; i < IO_MAX_DEVICES; i++)
            if (g_io_devices[i].in_use && g_io_devices[i].obj == handle)
                dev = g_io_devices[i].obj;
    }
    if (!dev) return STATUS_INVALID_PARAMETER;

    int slot = irp_pool_alloc();
    if (slot < 0) return STATUS_NO_MEMORY;
    NT_IRP *irp = &g_irp_pool[slot];
    irp->UserBuffer = buf;
    IO_STACK_LOCATION *sl = &g_irp_stack[slot][IO_STACK_SIZE - 1];
    memset(sl, 0, sizeof(*sl));
    sl->MajorFunction = IRP_MJ_WRITE;
    sl->Parameters.Write.Length = len;

    NTSTATUS st = wnti_IoCallDriver(dev, irp);
    if (iosb) {
        iosb->Status = irp->IoStatus.Status;
        iosb->Information = irp->IoStatus.Information;
    }
    irp_pool_free(slot);
    return st;
}

/* wnti_NtCreateFile / wnti_NtClose: 简化 - 直接返回设备对象作为 handle */
NTSTATUS wnti_NtCreateFile(void **handle, ULONG access, void *obj_attr,
                      WNT_IO_STATUS_BLOCK *iosb, int64_t *alloc_size,
                      ULONG attrs, ULONG share, ULONG disposition,
                      ULONG options, void *ea, ULONG ea_len)
{
    (void)access; (void)alloc_size; (void)attrs; (void)share;
    (void)disposition; (void)options; (void)ea; (void)ea_len;

    /* 从 OBJECT_ATTRIBUTES.ObjectName 拿名字, 匹配我们的设备名表 */
    /* obj_attr 在 MS ABI 下由 thunk 传入; 简化: 返回第一个设备 */
    IO_DEVICE_OBJECT *dev = NULL;
    for (int i = 0; i < IO_MAX_DEVICES; i++) {

        if (g_io_devices[i].in_use) { dev = g_io_devices[i].obj; break; }
    }
    if (!dev) {
        if (iosb) iosb->Status = STATUS_NO_SUCH_DEVICE;
        return STATUS_NO_SUCH_DEVICE;
    }
    *handle = dev;
    if (iosb) iosb->Status = STATUS_SUCCESS;
    return STATUS_SUCCESS;
}

NTSTATUS wnti_NtClose(void *handle) { (void)handle; return STATUS_SUCCESS; }

/* wnti_KeQuerySystemTime - 很多驱动初始化用 */
void wnti_KeQuerySystemTime(int64_t *time)
{
    if (!time) return;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    /* Windows FILETIME: 100ns since 1601-01-01 */
    *time = (int64_t)(ts.tv_sec) * 10000000LL + 116444736000000000LL
          + ts.tv_nsec / 100;
}
