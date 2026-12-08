/*
 * wine_nt_runtime.h - Wine ntdll bridge <-> driver runtime 接口
 *
 * 由 wine_nt_impl.c 提供实现 (PE 加载 + NT API + DriverEntry 执行).
 * wine_nt.c 只做路径识别 + handle 表.
 *
 * 两种编译上下文:
 *   [__WINESRC__] 编进 ntdll.so: 类型全部用 Wine 的 (winnt.h 等),
 *                 runtime.h 只声明函数, 零 typedef.
 *   [独立编译]    测试/build 用: 自带最小 typedef.
 */
#ifndef WINE_NT_RUNTIME_H
#define WINE_NT_RUNTIME_H

#include <stdint.h>

/* NTSTATUS 独立定义 (wine 编译单元时 winternl.h 也会定义同名 - GNU17 允许) */
typedef int32_t NTSTATUS;

/* NT 内核 IO_STATUS_BLOCK - 两种上下文统一定义 (无 wine 同名类型) */
typedef struct _WNT_IO_STATUS_BLOCK {
    union { uint32_t Status; void *Pointer; };
    uint64_t Information;
} WNT_IO_STATUS_BLOCK;

#ifdef __WINESRC__
#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winnt.h"
#include "winioctl.h"
#else
typedef uint32_t NTSTATUS;
typedef uint32_t ULONG;
typedef uint64_t ULONG64;
#ifndef HANDLE
#define HANDLE void *
#endif
#endif  /* __WINESRC__ */

#ifdef __cplusplus
extern "C" {
#endif

/* NTSTATUS 常量 (两种上下文统一用 WNT_ 前缀避免冲突) */
#define WNT_STATUS_SUCCESS            ((NTSTATUS)0x00000000)
#define WNT_STATUS_INVALID_HANDLE     ((NTSTATUS)0xC0000008)
#define WNT_STATUS_INVALID_PARAMETER  ((NTSTATUS)0xC000000D)
#define WNT_STATUS_NO_SUCH_DEVICE     ((NTSTATUS)0xC000000E)
#define WNT_STATUS_DEVICE_NOT_READY   ((NTSTATUS)0xC00000A1)
#define WNT_STATUS_NOT_SUPPORTED      ((NTSTATUS)0xC00000BB)

/* ---- runtime 生命周期 ---- */
int  wnt_runtime_init(void);
void wnt_runtime_shutdown(void);
int  wnt_runtime_load_driver(const char *sys_path);

/* ---- 设备访问 (runtime API) ----
 * 注意: 参数名与 Wine 的 IO_STATUS_BLOCK 兼容 (NTSTATUS + ULONG_PTR Information). */
NTSTATUS wnt_rt_open(uint32_t dev_id, uint32_t access,
                     WNT_IO_STATUS_BLOCK *iosb, void **dev_obj);
NTSTATUS wnt_rt_read(uint32_t dev_id, WNT_IO_STATUS_BLOCK *iosb,
                     void *buf, uint32_t len, int64_t *off, uint32_t key);
NTSTATUS wnt_rt_write(uint32_t dev_id, WNT_IO_STATUS_BLOCK *iosb,
                      void *buf, uint32_t len, int64_t *off, uint32_t key);
NTSTATUS wnt_rt_ioctl(uint32_t dev_id, WNT_IO_STATUS_BLOCK *iosb, uint32_t code,
                      void *in_buf, uint32_t in_size,
                      void *out_buf, uint32_t out_size);
NTSTATUS wnt_rt_close(uint32_t dev_id);

#ifdef __cplusplus
}
#endif

#endif  /* WINE_NT_RUNTIME_H */
