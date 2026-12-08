/*
 * wine_nt.c - Wine NT driver runtime bridge (in ntdll.so)
 *
 * 让 Wine 里的 App 打开 \\Device\\WineHid* 等设备路径时, 进入我们的
 * 用户态驱动运行时 (ntapi/ + driver_runner/), 而不是 Wine 的 unix 后端.
 *
 * 分层:
 *   [App]  NtCreateFile/NtReadFile/NtWriteFile/NtDeviceIoControlFile/NtClose
 *      |
 *   [wine_nt]  路径识别 + handle 表 + IRP 构造
 *      |
 *   [wine_nt_impl.c]  NT API C 实现 (ntapi_impl 的精简同步版)
 *      |
 *   [真 .sys 驱动]  MajorFunction dispatch (mmap RWX 的 PE)
 *
 * 与 winediskd 的区别: 不需要外部 daemon, 全在 ntdll 进程内.
 */
#include "config.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winnt.h"
#include "winioctl.h"
#include "winternl.h"
#include "ddk/wdm.h"
#include "wine/debug.h"
#include "unix_private.h"

#include "wine_nt_runtime.h"
#include "wine_nt_log.h"

/* ---- handle 表: Win32 HANDLE -> 驱动 Runtime 的 device ---- */
#define WNT_MAX_HANDLES 256
static struct {
    void   *handle;         /* Win32 HANDLE */
    uint32_t dev_id;        /* runtime 的 device id */
    uint32_t access;
} wnt_handles[WNT_MAX_HANDLES];

static uint32_t wnt_lookup(void *h)
{
    for (int i = 0; i < WNT_MAX_HANDLES; i++)
        if (wnt_handles[i].handle == h) return wnt_handles[i].dev_id;
    return 0;
}

static int wnt_register(void *h, uint32_t dev_id, uint32_t access)
{
    for (int i = 0; i < WNT_MAX_HANDLES; i++) {
        if (!wnt_handles[i].handle) {
            wnt_handles[i].handle = h;
            wnt_handles[i].dev_id = dev_id;
            wnt_handles[i].access = access;
            return 0;
        }
    }
    return -1;
}

static void wnt_unregister(void *h)
{
    for (int i = 0; i < WNT_MAX_HANDLES; i++)
        if (wnt_handles[i].handle == h) {
            wnt_handles[i].handle = 0;
            wnt_handles[i].dev_id = 0;
            return;
        }
}

/* ---- 设备路径识别 (NT 格式, WCHAR) ----
 * Wine 的 NtCreateFile 传入 NT 路径 (如 \??\WineHid0 / \Device\WineHid0).
 * 我们的逻辑设备命名空间:
 *   \Device\WineHid#N     (总线)
 *   \Device\WineHidDev#N  (设备)
 * Win32 侧用 \\.\WineHid0, 会被 RtlDosPathNameToNtPathName 转成 \??\WineHid0.
 */
int wnt_is_nt_dev_path(const WCHAR *nt_path)
{
    if (!nt_path) return 0;
    /* 匹配 \??\WineHid 或 \Device\WineHid 开头 */
    static const WCHAR p1[] = { '\\','?','?','\\','W','i','n','e',0 };
    static const WCHAR p2[] = { '\\','D','e','v','i','c','e','\\','W','i','n','e',0 };
    size_t i;
    for (i = 0; p1[i]; i++)
        if (nt_path[i] != p1[i]) break;
    if (!p1[i] && (nt_path[i] == 'H')) return 1;
    for (i = 0; p2[i]; i++)
        if (nt_path[i] != p2[i]) break;
    if (!p2[i] && (nt_path[i] == 'H')) return 1;
    return 0;
}

/* 从 NT 路径尾部取设备 ID: \??\WineHid0 -> 1 (dev_id 从 1 开始) */
static uint32_t wnt_parse_dev_id(const WCHAR *nt_path)
{
    if (!nt_path) return 0;
    size_t len = 0;
    while (nt_path[len]) len++;
    size_t i = len;
    while (i > 0 && nt_path[i-1] >= '0' && nt_path[i-1] <= '9') i--;
    if (i >= len) return 0;   /* 无数字 */
    return (uint32_t)(nt_path[i] - '0') + 1;
}

/* ---- runtime 初始化 (lazy, 首次设备访问时触发) ---- */
static int wnt_ready;
static pthread_mutex_t wnt_init_lock = PTHREAD_MUTEX_INITIALIZER;

static int wnt_ensure_ready(void)
{
    pthread_mutex_lock(&wnt_init_lock);
    if (!wnt_ready) {
        wnt_ready = (wnt_runtime_init() == 0) ? 1 : -1;
    }
    int ok = (wnt_ready == 1);
    pthread_mutex_unlock(&wnt_init_lock);
    return ok;
}

/* ---- 公开钩子 (被 file.c 调用) ---- */

/* 尝试把该 unix_name 当我们的设备打开.
 * 返回 0 成功 (*handle 已填), 非 0 = 不是我们的设备或失败 (调用方走原路径). */
int wnt_try_open(const WCHAR *nt_path, ACCESS_MASK access, HANDLE *handle)
{
    if (!nt_path || !wnt_is_nt_dev_path(nt_path)) return -1;
    if (!wnt_ensure_ready()) return -2;

    uint32_t dev_id = wnt_parse_dev_id(nt_path);
    if (!dev_id) return -3;

    /* 走 runtime 的设备打开 */
    WNT_IO_STATUS_BLOCK iosb;
    memset(&iosb, 0, sizeof(iosb));
    void *dev_obj = NULL;
    NTSTATUS st = wnt_rt_open(dev_id, access, &iosb, &dev_obj);
    if (st != STATUS_SUCCESS) return -4;

    *handle = (HANDLE)dev_obj;
    wnt_register(*handle, dev_id, access);
    return 0;
}

NTSTATUS wnt_read(HANDLE handle, IO_STATUS_BLOCK *io, void *buf, ULONG len,
                  LARGE_INTEGER *offset, ULONG *key)
{
    uint32_t dev_id = wnt_lookup(handle);
    if (!dev_id) return STATUS_INVALID_HANDLE;
    if (!wnt_ensure_ready()) return STATUS_DEVICE_NOT_READY;

    WNT_IO_STATUS_BLOCK iosb;
    memset(&iosb, 0, sizeof(iosb));
    int64_t off = offset ? offset->QuadPart : 0;
    NTSTATUS st = wnt_rt_read(dev_id, &iosb, buf, len, &off, key ? *key : 0);
    if (io) {
        io->Pointer = (void *)(ULONG_PTR)iosb.Status;
        io->Information = iosb.Information;
    }
    return st;
}

NTSTATUS wnt_write(HANDLE handle, IO_STATUS_BLOCK *io, const void *buf,
                   ULONG len, LARGE_INTEGER *offset, ULONG *key)
{
    uint32_t dev_id = wnt_lookup(handle);
    if (!dev_id) return STATUS_INVALID_HANDLE;

    WNT_IO_STATUS_BLOCK iosb;
    memset(&iosb, 0, sizeof(iosb));
    int64_t off = offset ? offset->QuadPart : 0;
    NTSTATUS st = wnt_rt_write(dev_id, &iosb, (void *)buf, len, &off, key ? *key : 0);
    if (io) {
        io->Pointer = (void *)(ULONG_PTR)iosb.Status;
        io->Information = iosb.Information;
    }
    return st;
}

NTSTATUS wnt_ioctl(HANDLE handle, IO_STATUS_BLOCK *io, ULONG code,
                   void *in_buf, ULONG in_size, void *out_buf, ULONG out_size)
{
    uint32_t dev_id = wnt_lookup(handle);
    if (!dev_id) return STATUS_INVALID_HANDLE;

    WNT_IO_STATUS_BLOCK iosb;
    memset(&iosb, 0, sizeof(iosb));
    NTSTATUS st = wnt_rt_ioctl(dev_id, &iosb, code, in_buf, in_size,
                               out_buf, out_size);
    if (io) {
        io->Pointer = (void *)(ULONG_PTR)iosb.Status;
        io->Information = iosb.Information;
    }
    return st;
}

NTSTATUS wnt_close(HANDLE handle)
{
    uint32_t dev_id = wnt_lookup(handle);
    if (!dev_id) return STATUS_INVALID_HANDLE;
    wnt_rt_close(dev_id);
    wnt_unregister(handle);
    return STATUS_SUCCESS;
}

/* ---- hooked 查询 (Wine file.c/server.c 用) ---- */
int wnt_read_hooked(HANDLE h)   { return wnt_lookup(h) != 0; }
int wnt_write_hooked(HANDLE h)  { return wnt_lookup(h) != 0; }
int wnt_ioctl_hooked(HANDLE h)  { return wnt_lookup(h) != 0; }
int wnt_close_hooked(HANDLE h)  { return wnt_lookup(h) != 0; }
