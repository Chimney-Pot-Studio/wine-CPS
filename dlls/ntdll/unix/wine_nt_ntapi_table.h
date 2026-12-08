/* nt_api_table.h - NT API 符号注册表
 *
 * 驱动导入表解析到的函数名 -> 我们 ntapi_impl.c 的实现地址.
 * 后续用脚本从真 ntoskrnl.exe/hal.dll 导出表 + 本表自动生成.
 */
#ifndef NT_API_TABLE_H
#define NT_API_TABLE_H

/* 由 iat_bind.c 的 extern 引用 */
struct nt_api_entry {
    const char *dll;
    const char *name;
    void *fn;
};

/* 在 nt_api_table.c 中定义: 每条 = {"ntoskrnl.exe", "ExAllocatePoolWithTag", ExAllocatePoolWithTag} */

/* 声明辅助宏 */
#define NT_API(dll, fn)   { dll, #fn, (void *)fn }

#endif
