/* driver_runner.h - 在 Ring 3 执行驱动的 DriverEntry
 *
 * 流程:
 *   1. pe_load_file 加载 .sys
 *   2. iat_bind 绑定导入表
 *   3. 构造 DRIVER_OBJECT (Windows 内核本该做的事)
 *   4. 通过函数指针调用 DriverEntry(drv, regpath)
 *
 * 关于"在 Ring 3 执行原生 x64 代码":
 *   镜像 mmap 为 RWX, relocations 已应用, IAT 已绑定我们的 C 函数.
 *   DriverEntry 是原生 machine code, 直接调 (void(*)(void*,void*))() 即可.
 */
#ifndef DRIVER_RUNNER_H
#define DRIVER_RUNNER_H

#include "wine_nt_pe_load.h"

/* DriverEntry 原型: NTSTATUS DriverEntry(PDRIVER_OBJECT, PUNICODE_STRING) */
typedef int (*driver_entry_fn)(void *driver_object, void *registry_path);

/* 加载 + 绑定 + 调用 DriverEntry.
 * 返回 DriverEntry 的 NTSTATUS. */
int driver_run(const char *sys_path,
               driver_entry_fn *out_entry,
               void **out_driver_obj);

/* MS x64 调用约定的裸调用封装 (栈对齐 + shadow space) */
int driver_call_entry(driver_entry_fn entry,
                      void *driver_object,
                      void *registry_path);

#endif