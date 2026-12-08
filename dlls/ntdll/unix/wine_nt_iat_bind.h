/* iat_bind.h - 导入表绑定 (IAT binding)
 *
 * 把 PE 镜像的 IAT 槽位指向我们的 NT API 实现.
 * 未解析的函数绑定到一个通用 stub, 该 stub 记录调用并返回
 * STATUS_NOT_IMPLEMENTED - 方便后续补齐.
 */
#ifndef IAT_BIND_H
#define IAT_BIND_H

#include "wine_nt_pe_load.h"

/* 每个导入函数绑定时调用.
 * 返回:
 *   - 非 NULL: 绑定到该函数地址
 *   - NULL: 使用通用 stub (会记录 + 返回失败)
 * dll 和 name 均保证非 NULL. */
typedef void *(*pe_resolver_fn)(const char *dll, const char *name, uint64_t ordinal, void *ud);

/* 绑定 img 的所有导入. resolver 返回的地址写入 IAT.
 * 返回成功绑定的槽位数. */
int iat_bind(PE_IMAGE *img, pe_resolver_fn resolver, void *ud);

/* 默认 resolver: 内置常用 NT API 表 (ntapi_impl.c 的导出) */
void *iat_bind_default_resolver(const char *dll, const char *name, uint64_t ordinal, void *ud);

/* ---- 内置 stub 统计 (测试用) ---- */
struct iat_stub_stat {
    const char *name;
    unsigned int count;
};
int iat_get_stub_stats(struct iat_stub_stat *out, int max);

/* Stub 行为控制 */
extern int g_iat_stub_log;       /* 1=打印每个 stub 调用 */

#endif /* IAT_BIND_H */