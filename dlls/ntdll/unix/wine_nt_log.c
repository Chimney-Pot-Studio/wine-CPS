/* wine_nt_log.c - 日志初始化 + 输出实现 */
#include <sys/types.h>   /* ssize_t: 必须在任何 wine 头之前 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/stat.h>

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

/* banner 只打一次 (per-uid).
 * wine 一次运行会 fork/exec 十几个进程 (wineserver, start.exe, services...),
 * 每个都 dlopen ntdll.so 并跑 init; 若不去重, 一条 --pf 会刷出十几行 banner.
 * 用 O_CREAT|O_EXCL 的原子性判定, 无需锁.
 * 每次 "wine --pf" 是新的 shell 调用, 但 /tmp 标记会跨进程存活 →
 * 故标记文件名带 ppid 不适用 (子进程 ppid 不同). 改用:
 * 标记文件由**第一个**进程创建, 之后 3 秒内的后续进程都视为"同一次运行".
 * 超过 3 秒即可再次打 (允许用户连续两次运行各自看到 banner). */
static int banner_done(void)
{
    static const char *tmpl = "/tmp/.wine_nt_banner";
    char path[256];
    struct stat st;
    int fd;

    snprintf(path, sizeof(path), "%s.%d", tmpl, (int)getuid());

    /* 已存在且新于 5 秒 → 同一次运行, 跳过 */
    if (!stat(path, &st))
    {
        if (time(NULL) - st.st_mtime < 5)
            return 1;
        unlink(path);
    }

    /* 原子创建: 抢到的那个才有资格打 banner */
    fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (fd < 0)
        return 1;   /* 别人抢到了 */
    close(fd);
    return 0;
}

void wine_nt_log_init(void)
{
    if (g_wnt_log_inited) return;
    g_wnt_log_inited = 1;

    int level = WNT_LOG_SILENT;
    const char *src = NULL;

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
        src = "WINE_NT_DEBUG";
        g_wnt_log_level = level;
        goto banner;
    }

    /* 3. -D / --pf → FULL (loader.c parse_wine_target_args 已设 WINE_NT_DEBUG,
     *    这里兜底处理直接读 cmdline 的情况, 例如 WINE 未走 __wine_main 时) */
    if (cmdline_has_debug_flag()) {
        level = WNT_LOG_FULL;
        src = "-D/--pf";
    }

    g_wnt_log_level = level;

banner:
    /* 诊断行: 让 -D / --pf / WINE_NT_DEBUG 在**任何**场景都留下可见证据.
     * 之前这些开关只在签名检查/策略/IAT 绑定等调用点才会输出, 而
     * "wine --pf cmd" / "winecfg --pf" 这类不加载驱动的运行里根本没有
     * wine_nt 代码执行 —— 开关其实生效了, 但用户看不到任何东西,
     * 无法区分"生效但无事可记"和"完全没生效".
     * WINE_NT_NO_BANNER=1 可关掉这一行 (保留其余日志). */
    if (level > 0 && !getenv("WINE_NT_NO_BANNER") && !banner_done())
        fprintf(stderr, "[wnt] driver-runtime logging ON (level=%d, via %s)\n",
                level, src ? src : "default");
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
/* ---- __wine_main early hook ----
 * 注意: wine_nt_log_init() 有 g_wnt_log_inited 一次性锁.
 * 若 -D/--pf 的 setenv 发生在本函数之后, 本次 init 读到 SILENT 并
 * 永久锁死 (驱动加载路径的 init 会直接 return).
 * 因此这里**只转发**, 语义与原本的 "init 一次" 一致 ——
 * 真正的开关仍由 wine_nt_log_init() 的 env/cmdline 兜底负责.
 * 若日后要修 "非驱动场景无日志", 需同时放开 g_wnt_log_inited 锁. */
void wine_nt_log_init_early(void)
{
    wine_nt_log_init();
}
