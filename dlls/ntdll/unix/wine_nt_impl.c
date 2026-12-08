/*
 * wine_nt_impl.c - 驱动 runtime for Wine ntdll bridge
 *
 * 复用 ntapi/ + driver_runner/ 的能力, 但作为"库"编译进 ntdll.so.
 * 为简化: 这里自带一份最小 Io 设备表 (不依赖 ntapi_impl 的静态结构).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>

#include "wine_nt_runtime.h"

/* == PE 加载器 + IAT 绑定 (复用 /mnt/d/wine_nt/loader) ==
 * 为了自包含, 将 pe_load.h/c 的副本编入. 这里 include 原型. */
#include "wine_nt_pe_load.h"
#include "wine_nt_iat_bind.h"
#include "wine_nt_log.h"
#include "wine_nt_policy.h"

/* ==== 设备注册表 ==== */
typedef struct {
    int16_t Type;
    int16_t Size;
    void *DeviceObject;
    uint32_t Flags;
    void *DriverStart;
    uint32_t DriverSize;
    void *DriverSection;
    void *DriverExtension;
    struct { uint16_t Length, MaximumLength; char *Buffer; } DriverName;
    void *HardwareDatabase;
    void *FastIoDispatch;
    void *DriverInit;
    void *DriverStartIo;
    void *DriverUnload;
    void *MajorFunction[28];
} IO_DRIVER_OBJECT_SYSV;

#define WNT_MAX_DEVS 16
struct wnt_dev {
    uint32_t dev_id;
    int      in_use;
    IO_DRIVER_OBJECT_SYSV *drv;   /* MS-ABI 不兼容: 用原始 void* 布局 */
    void *dev_obj;                /* 驱动创建的 DEVICE_OBJECT (驱动侧 ABI) */
    void *entry;                  /* DriverEntry */
    PE_IMAGE *img;
};
static struct wnt_dev g_devs[WNT_MAX_DEVS];
static int g_dev_next_id = 1;
static int g_rt_ready;


/* NT API 转发 - 由外部提供 (ntapi_impl.c 的 extern) */
extern void *wnt_find_ntapi(const char *name);

/* 默认驱动路径 (可通过环境变量覆盖) */
static const char *default_drv_path(void)
{
    const char *p = getenv("WINE_NT_DRIVER");
    if (p) return p;
    return "hello_sys.sys";
}

int wnt_runtime_load_driver(const char *sys_path)
{
    wine_nt_log_init();

    /* 安全策略: 未签名驱动默认拒绝 (除非 AllowUnsigned). */
    wnt_policy_result_t pol;
    /* 当前 Ring3 runtime = USER_MODE (有"仍然运行"按钮).
     * BT/KO 路线实现后用 WNT_CLASS_KERNEL 调用同一函数. */
    int prc = wnt_policy_load_driver_ex(sys_path, WNT_CLASS_USER, &pol);
    if (prc != WNT_POLICY_OK || !pol.allowed)
        return -16;   /* -EACCES: 被策略拒绝 */
    PE_IMAGE *img = pe_load_file(sys_path);
    if (!img) return -1;

    iat_bind(img, iat_bind_default_resolver, NULL);

    /* RWX */
    size_t sz = (img->image_size + 0xFFF) & ~0xFFFUL;
    if (mprotect(img->image_base, sz, PROT_READ|PROT_WRITE|PROT_EXEC) != 0) {
        WNT_LOG2("[wine_nt] warning: mprotect RWX failed\n");
    }

    void *entry = img->entry_point;
    if (!entry) entry = pe_get_export(img, "DriverEntry");
    if (!entry) { pe_free(img); return -2; }

    /* slot */
    int slot = -1;
    for (int i = 0; i < WNT_MAX_DEVS; i++)
        if (!g_devs[i].in_use) { slot = i; break; }
    if (slot < 0) { pe_free(img); return -3; }

    g_devs[slot].in_use = 1;
    g_devs[slot].dev_id = g_dev_next_id++;
    g_devs[slot].img = img;
    g_devs[slot].entry = entry;

    /* 构造 DRIVER_OBJECT */
    IO_DRIVER_OBJECT_SYSV *drv = calloc(1, sizeof(*drv));
    drv->Type = 4;
    drv->Size = sizeof(*drv);
    drv->DriverName.Buffer = (char *)"\\Driver\\wine_nt";
    drv->DriverName.Length = 16;
    drv->DriverName.MaximumLength = 17;
    g_devs[slot].drv = drv;

    /* 调 DriverEntry (MS ABI) */
    typedef int (*fn2)(void *, void *) __attribute__((ms_abi));
    fn2 de = (fn2)entry;
    char reg[] = "\\Registry\\M";
    int st = de((void *)drv, (void *)reg);

    g_devs[slot].dev_obj = drv->DeviceObject;

    WNT_LOG2("[wine_nt] driver '%s' DriverEntry -> 0x%08x dev=%p\n",
            sys_path, st, drv->DeviceObject);
    return st == 0 ? 0 : -4;
}

int wnt_runtime_init(void)
{
    if (g_rt_ready) return g_rt_ready > 0 ? 0 : -1;

    const char *path = default_drv_path();
    int rc = wnt_runtime_load_driver(path);
    if (rc != 0) {
        WNT_LOG2("[wine_nt] driver load failed (%d) for '%s'\n", rc, path);
        g_rt_ready = -1;
        return -1;
    }
    g_rt_ready = 1;
    return 0;
}

void wnt_runtime_shutdown(void)
{
    for (int i = 0; i < WNT_MAX_DEVS; i++) {
        if (g_devs[i].in_use) {
            if (g_devs[i].drv) free(g_devs[i].drv);
            if (g_devs[i].img) pe_free(g_devs[i].img);
            g_devs[i].in_use = 0;
        }
    }
    g_rt_ready = 0;
}

static struct wnt_dev *dev_by_id(uint32_t id)
{
    for (int i = 0; i < WNT_MAX_DEVS; i++)
        if (g_devs[i].in_use && g_devs[i].dev_id == id) return &g_devs[i];
    return NULL;
}

NTSTATUS wnt_rt_open(uint32_t dev_id, uint32_t access,
                     WNT_IO_STATUS_BLOCK *iosb, void **dev_obj)
{
    struct wnt_dev *d = dev_by_id(dev_id);
    if (!d) return WNT_STATUS_NO_SUCH_DEVICE;
    if (!d->dev_obj) return WNT_STATUS_DEVICE_NOT_READY;
    if (iosb) { iosb->Status = WNT_STATUS_SUCCESS; iosb->Information = 0; }
    if (dev_obj) *dev_obj = d->dev_obj;
    (void)access;
    return WNT_STATUS_SUCCESS;
}

/* IRP 分发: 复用 ntapi_impl.c 的 Io 管理器 (dev_obj 即 handle) */
extern NTSTATUS wnti_NtReadFile(void *handle, void *evt, void *apc, void *apc_ctx,
                           WNT_IO_STATUS_BLOCK *iosb, void *buf, uint32_t len,
                           int64_t *off, uint32_t key);
extern NTSTATUS wnti_NtWriteFile(void *handle, void *evt, void *apc, void *apc_ctx,
                            WNT_IO_STATUS_BLOCK *iosb, void *buf, uint32_t len,
                            int64_t *off, uint32_t key);

/* IRP 分发: 复用 ntapi_impl.c 的 Io 管理器 (dev_obj 即 handle) */
extern NTSTATUS wnti_NtReadFile(void *handle, void *evt, void *apc, void *apc_ctx,
                           WNT_IO_STATUS_BLOCK *iosb, void *buf, uint32_t len,
                           int64_t *off, uint32_t key);
extern NTSTATUS wnti_NtWriteFile(void *handle, void *evt, void *apc, void *apc_ctx,
                            WNT_IO_STATUS_BLOCK *iosb, void *buf, uint32_t len,
                            int64_t *off, uint32_t key);

NTSTATUS wnt_rt_read(uint32_t dev_id, WNT_IO_STATUS_BLOCK *iosb,
                     void *buf, uint32_t len, int64_t *off, uint32_t key)
{
    struct wnt_dev *d = dev_by_id(dev_id);
    if (!d || !d->dev_obj) return WNT_STATUS_NO_SUCH_DEVICE;
    return wnti_NtReadFile(d->dev_obj, NULL, NULL, NULL, iosb, buf, len, off, key);
}

NTSTATUS wnt_rt_write(uint32_t dev_id, WNT_IO_STATUS_BLOCK *iosb,
                      void *buf, uint32_t len, int64_t *off, uint32_t key)
{
    struct wnt_dev *d = dev_by_id(dev_id);
    if (!d || !d->dev_obj) return WNT_STATUS_NO_SUCH_DEVICE;
    return wnti_NtWriteFile(d->dev_obj, NULL, NULL, NULL, iosb, buf, len, off, key);
}

NTSTATUS wnt_rt_ioctl(uint32_t dev_id, WNT_IO_STATUS_BLOCK *iosb, uint32_t code,
                      void *in_buf, uint32_t in_size,
                      void *out_buf, uint32_t out_size)
{
    (void)dev_id; (void)iosb; (void)code;
    (void)in_buf; (void)in_size; (void)out_buf; (void)out_size;
    return WNT_STATUS_NOT_SUPPORTED;   /* TODO: IRP_MJ_DEVICE_CONTROL */
}

NTSTATUS wnt_rt_close(uint32_t dev_id)
{
    (void)dev_id;
    return WNT_STATUS_SUCCESS;
}
