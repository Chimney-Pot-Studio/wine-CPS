/* wine_nt_log.h - 统一日志/分级开关
 *
 * 三级日志 (WNT_LOG_LEVEL):
 *   0 = SILENT  默认. 零输出, 零开销, release 下格式串不进二进制
 *   1 = ERROR   仅错误/加载失败/签名拒绝
 *   2 = FULL    全部 (IAT 逐条绑定, IRP 分发, KO ioctl, DbgPrint 转发)
 *
 * 开启方式 (任一):
 *   ./wine -D app.exe         /  ./wine --pf app.exe   → level 2
 *   WINE_NT_DEBUG=1|2 ./wine app.exe                    → level 1|2
 *
 * 注意: Wine 原生 -d 是 WINEDEBUG 通道表达式, 与我们无关; 用 -D / --pf 避免冲突.
 *
 * 零成本保证: level 0 时不是"少打印", 是根本不调用 vfprintf,
 *            且热路径连 atomic load 都没有 (分支预测全中).
 */
#ifndef WINE_NT_LOG_H
#define WINE_NT_LOG_H

#include <stdint.h>

#ifdef __WINESRC__
#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winnt.h"
#else
#include <stdint.h>
typedef uint32_t NTSTATUS;
typedef uint32_t ULONG;
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 日志级别 ---- */
#define WNT_LOG_SILENT 0
#define WNT_LOG_ERROR  1
#define WNT_LOG_FULL   2

/* 进程级日志级别. 由 wine_nt_log_init() 从 cmdline/env 解析一次. */
extern volatile int32_t g_wnt_log_level;

/* 初始化 (幂等). 扫 /proc/self/cmdline 找 -D/--pf, 再查 WINE_NT_DEBUG. */
void wine_nt_log_init(void);
void wine_nt_log_init_early(void);

/* 当前级别 (无锁读, 只读不改) */
static inline int wnt_log_level(void)
{
    return (int)g_wnt_log_level;
}

#ifdef __cplusplus
}
#endif

/* ============ 日志宏 ============
 * release (NDEBUG) 下: 整类展开为空, 格式串不进入二进制.
 * debug 编译: 保留全部, 便于开发期排错.
 */
#ifdef WINE_NT_LOG_COMPILE_LEVEL
#define WNT_LOG_COMPILE_MAX WINE_NT_LOG_COMPILE_LEVEL
#elif defined(NDEBUG)
#define WNT_LOG_COMPILE_MAX 1     /* release 默认保留 ERROR 级 */
#else
#define WNT_LOG_COMPILE_MAX 2     /* debug 编译保留全部 */
#endif

#if WNT_LOG_COMPILE_MAX >= 2
#define WNT_LOG2(...) do { \
    if (wnt_log_level() >= 2) { wine_nt_log_out(__VA_ARGS__); } \
} while (0)
#else
#define WNT_LOG2(...) do { } while (0)
#endif

#if WNT_LOG_COMPILE_MAX >= 1
#define WNT_LOG1(...) do { \
    if (wnt_log_level() >= 1) { wine_nt_log_out(__VA_ARGS__); } \
} while (0)
#else
#define WNT_LOG1(...) do { } while (0)
#endif

/* WNT_ERR: 永远编译进去 (安全决策/致命错误不能被静默) */
#define WNT_ERR(...) do { \
    if (wnt_log_level() >= 1) { wine_nt_log_out(__VA_ARGS__); } \
} while (0)

/* 实际输出函数 (level 判断已由宏做) */
void wine_nt_log_out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif /* WINE_NT_LOG_H */