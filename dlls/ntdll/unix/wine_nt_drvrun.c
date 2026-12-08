/* driver_runner.c - 在 Ring 3 执行驱动的 DriverEntry */
#include <stdio.h>
#include <sys/mman.h>
#include <stdlib.h>
#include <string.h>

#include "wine_nt_drvrun.h"
#include "wine_nt_pe_load.h"
#include "wine_nt_iat_bind.h"
#include "wine_nt_ntapi.h"
#include "wine_nt_log.h"

/* 让镜像可执行: pe_load 时 mmap 是 RW, 这里改成 RWX */
static int make_executable(PE_IMAGE *img)
{
    /* 镜像是一整块 mmap. mprotect 整块 */
    size_t sz = (img->image_size + 0xFFF) & ~0xFFFUL;
    if (mprotect(img->image_base, sz, PROT_READ | PROT_WRITE | PROT_EXEC) != 0)
        return -1;
    return 0;
}

int driver_run(const char *sys_path,
               driver_entry_fn *out_entry,
               void **out_driver_obj)
{
    if (out_entry) *out_entry = NULL;
    if (out_driver_obj) *out_driver_obj = NULL;

    PE_IMAGE *img = pe_load_file(sys_path);
    if (!img) {
        WNT_LOG2("pe_load_file(%s) failed\n", sys_path);
        return -1;
    }

    /* 绑定 IAT (MS ABI thunk) */
    int bound = iat_bind(img, iat_bind_default_resolver, NULL);
    if (bound <= 0) {
        WNT_LOG2("iat_bind bound nothing\n");
        pe_free(img);
        return -1;
    }

    /* RWX */
    if (make_executable(img) != 0)
        WNT_LOG2("warning: mprotect RWX failed (exec may fault)\n");

    /* DriverEntry: entry point 或导出表 */
    void *entry = img->entry_point;
    if (!entry)
        entry = pe_get_export(img, "DriverEntry");
    if (!entry) {
        WNT_LOG2("no DriverEntry found\n");
        pe_free(img);
        return -1;
    }

    if (out_entry) *out_entry = (driver_entry_fn)entry;
    /* driver_obj 由 caller 构造 (需要 DRIVER_OBJECT ABI) */
    return 0;
}

/* MS x64 裸调用. Linux SysV 下用 GCC 扩展 __attribute__((ms_abi)) 保证
 * 我们传给驱动的 driver_object 布局正确, 且从 MS 约定拿到返回值. */
int driver_call_entry(driver_entry_fn entry,
                      void *driver_object,
                      void *registry_path)
{
    if (!entry) return -1;
    typedef int (*msabi_fn2)(void *, void *) __attribute__((ms_abi));
    msabi_fn2 fn = (msabi_fn2)entry;
    return fn(driver_object, registry_path);
}