/* wine_nt_policy.h - 驱动加载安全策略
 *
 * 决策链 (wnt_policy_load_driver):
 *   1. 签名有效 (链到内嵌微软中间 CA)              → 放行
 *   2. 未签名/签名无效:
 *      a. AllowUnsigned == 1 (winecfg 勾选)         → 放行 (等价 testsigning)
 *      b. 否则                                     → 拒绝 + 告知用户
 *
 * 告知手段 (分级, 环境不支持自动降级):
 *   - 安全桌面 (真机 + 空闲 VT + KMS/DRM)          → 最强, 恶意程序无法干扰
 *   - 全屏 + input grab (X11/Wayland)              → 中, 挡普通应用
 *   - /dev/tty 强确认 (无图形环境)                 → 中, 不依赖 X
 *   - stderr 文本                                   → 兜底 (headless)
 */
#ifndef WINE_NT_POLICY_H
#define WINE_NT_POLICY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* NTSTATUS 风格 */
#define WNT_POLICY_OK              0   /* 放行 */
#define WNT_POLICY_DENIED          1   /* 拒绝 (未签名且未授权) */
#define WNT_POLICY_ERR_IO          2   /* 读文件失败 */

/* 驱动运行在哪一环 — 决定安全策略强度 (2026-12-06 用户定调)
 *
 *   USER_MODE  = 我们当前的 Ring3 驱动运行时 (IAT 重定向)
 *                → 等价普通 Linux 用户进程, 最坏情况就是不越权
 *                → 未签名弹窗**保留"仍然运行"按钮**, 用户可自行决策
 *
 *   KERNEL_MODE = BT/KO 路线 (ntoskrnl 在宿主 Ring0 内翻译执行)
 *                → 无 EPT 隔离, guest 可读写宿主全部内存
 *                → 未签名**不给允许按钮**, 唯一放行是 winecfg
 */
typedef enum {
    WNT_CLASS_USER   = 0,
    WNT_CLASS_KERNEL = 1,
} wnt_class_t;

/* 告知方式 */
typedef enum {
    WNT_WARN_NONE      = 0,   /* 未告知 (放行路径) */
    WNT_WARN_TTY       = 1,   /* /dev/tty 强确认 */
    WNT_WARN_GRAB      = 2,   /* 全屏 + input grab */
    WNT_WARN_SECURE_DT = 3,   /* 真安全桌面 (VT 隔离) */
    WNT_WARN_STDERR    = 4,   /* 兜底: 文本 */
} wnt_warn_kind_t;

/* 未签名驱动的处置结果 */
typedef struct {
    int                 allowed;     /* 1 = 最终放行, 0 = 拒绝 */
    wnt_warn_kind_t     warn_kind;   /* 实际用了哪种告知 */
    int                 available;    /* 告知界面是否成功展示 */
} wnt_policy_result_t;

/* 决定是否允许加载这个驱动. 弹窗/告知在此发生 (可能阻塞数秒).
 * 永不崩溃; 任何内部失败都按"拒绝"处理 (fail-closed). */
/* class: WNT_CLASS_USER 有"仍然运行"按钮; WNT_CLASS_KERNEL 没有 */
int wnt_policy_load_driver_ex(const char *sys_path, wnt_class_t cls,
                               wnt_policy_result_t *out);

/* 兼容旧调用: 等价 _ex(..., WNT_CLASS_USER, ...) */
int wnt_policy_load_driver(const char *sys_path, wnt_policy_result_t *out);

/* 用户点"仍然运行"后写入本次会话白名单 (仅 USER_MODE 有意义).
 * 只放行这一个文件, 不是全局开关. */
void wnt_policy_session_allow(const char *sys_path);
int  wnt_policy_session_allowed(const char *sys_path);

/* AllowUnsigned 开关 (winecfg 持久化). 读一次缓存. */
int wnt_policy_allow_unsigned(void);

/* 供 winecfg / 调试: 手动设定 (不持久化) */
void wnt_policy_set_allow_unsigned(int v);

/* 探测当前可用的最强告知方式 (供 winecfg 显示/日志) */
wnt_warn_kind_t wnt_warn_capability(void);

const char *wnt_warn_kind_str(wnt_warn_kind_t k);

#ifdef __cplusplus
}
#endif

#endif /* WINE_NT_POLICY_H */