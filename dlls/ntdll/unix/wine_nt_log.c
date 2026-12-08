/* wine_nt_log.c - 日志初始化 + 输出实现 */
#include <sys/types.h>   /* ssize_t: 必须在任何 wine 头之前 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#include "wine_nt_log.h"

#ifndef WINE_NT_LOG_PREFIX
#define WINE_NT_LOG_PREFIX "[wnt] "
#endif

#ifdef __WINESRC__
#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winnt.h"
#endif

volatile int32_t g_wnt_log_level = WNT_LOG_SILENT;
static int g_wnt_log_inited;

/* 匹配 argv: -D 或 --pf (独立参数) */
static int cmdline_has_debug_flag(void)
{
    char buf[4096];
    int fd = open("/proc/self/cmdline", O_RDONLY);
    if (fd < 0) return 0;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return 0;
    buf[n] = '\0';

    /* /proc/self/cmdline 是 NUL 分隔的参数数组 */
    int found = 0;
    char *p = buf;
    for (;;) {
        size_t len = strlen(p);
        if (len == 0) break;
        if (strcmp(p, "-D") == 0 || strcmp(p, "--pf") == 0) {
            found = 1;
            break;
        }
        p += len + 1;
        if (p >= buf + n) break;
    }
    return found;
}

void wine_nt_log_init(void)
{
    if (g_wnt_log_inited) return;
    g_wnt_log_inited = 1;

    int level = WNT_LOG_SILENT;

    /* 1. WINE_NT_QUIET 最高优先: 分发方/管理员强制静默.
     *    即使用户给了 -D 或 WINE_NT_DEBUG 也不输出 (策略不可被绕过). */
    const char *quiet = getenv("WINE_NT_QUIET");
    if (quiet && (quiet[0] == '1' || quiet[0] == 'y' || quiet[0] == 'Y' ||
                  quiet[0] == 'o' || quiet[0] == 'O')) {   /* on/1/yes */
        g_wnt_log_level = WNT_LOG_SILENT;
        return;
    }

    /* 2. WINE_NT_DEBUG 显式指定 (最灵活, 覆盖 -D) */
    const char *env = getenv("WINE_NT_DEBUG");
    if (env && env[0]) {
        int v = atoi(env);
        if (v >= 2) level = WNT_LOG_FULL;
        else if (v == 1) level = WNT_LOG_ERROR;
        else if (env[0] == 'a' || env[0] == 'A' || env[0] == 'y' || env[0] == 'Y')
            level = WNT_LOG_FULL;
        g_wnt_log_level = level;
        return;
    }

    /* 3. -D / --pf → FULL (loader.c parse_wine_target_args 已设 WINE_NT_DEBUG,
     *    这里兜底处理直接读 cmdline 的情况, 例如 WINE 未走 __wine_main 时) */
    if (cmdline_has_debug_flag()) {
        level = WNT_LOG_FULL;
    }

    g_wnt_log_level = level;
}

void wine_nt_log_out(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs(WINE_NT_LOG_PREFIX, stderr);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fflush(stderr);   /* 不加换行: 调用方的 fmt 自带 \n, 与 printf 语义一致 */
}

/* DbgPrint 的日志化版本: 供 wnti_DbgPrint 调用
 * fmt 已是 "格式串", 但驱动传的是单串时无法判断 → 统一按格式串处理.
 * 调用方负责确保 fmt 是合法格式串. */
void wine_nt_dbgprint_out(const char *fmt, ...)
{
    if ((int)g_wnt_log_level < 2) return;
    va_list ap;
    va_start(ap, fmt);
    fputs("[nt] ", stderr);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fflush(stderr);
}