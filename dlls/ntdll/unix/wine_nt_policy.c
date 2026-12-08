/* wine_nt_policy.c - 驱动加载安全策略实现 */
#include <sys/types.h>
#include <stdint.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wine_nt_policy.h"
#include "wine_nt_sign.h"
#include "wine_nt_log.h"

#ifdef __WINESRC__
#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winnt.h"
#endif

/* 从 Wine 注册表读 DWORD (HKCU\Software\Wine\wine_nt\AllowUnsigned).
 * 简化: 直接读文件形式的 hive 不可行, 用环境变量 + 文件标记结合:
 *   - 环境变量 WINE_NT_ALLOW_UNSIGNED=1 (最高优先, 便于脚本/测试)
 *   - 文件标记 ~/.wine/wine_nt_allow_unsigned (winecfg 写入的持久化)
 * 二期可改为直接读注册表 (需 wineserver RPC). */
static int allow_unsigned_cached = -1;   /* -1 = 未读 */

static int read_allow_unsigned_file(void)
{
    static const char *subdirs[] = { ".wine", "wine", NULL };
    const char *home = getenv("HOME");
    if (!home) home = "/root";
    for (int i = 0; subdirs[i]; i++) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s/wine_nt_allow_unsigned", home, subdirs[i]);
        struct stat st;
        if (stat(path, &st) == 0 && S_ISREG(st.st_mode))
            return 1;
    }
    return 0;
}

int wnt_policy_allow_unsigned(void)
{
    if (allow_unsigned_cached >= 0) return allow_unsigned_cached;

    int v = 0;
    const char *env = getenv("WINE_NT_ALLOW_UNSIGNED");
    if (env && (env[0] == '1' || env[0] == 'y' || env[0] == 'Y' ||
                env[0] == 'o' || env[0] == 'O')) {
        v = 1;
    } else if (read_allow_unsigned_file()) {
        v = 1;
    }
    allow_unsigned_cached = v;
    WNT_LOG2("wine_nt_policy: AllowUnsigned=%d\n", v);
    return v;
}

void wnt_policy_set_allow_unsigned(int v)
{
    allow_unsigned_cached = v ? 1 : 0;
}

/* ---- 告知能力探测 ---- */

/* 有无可交互的 TTY */
static int has_controlling_tty(void)
{
    int fd = open("/dev/tty", O_RDWR);
    if (fd >= 0) { close(fd); return 1; }
    return 0;
}

/* 有无图形环境 */
static int has_display(void)
{
    const char *d = getenv("DISPLAY");
    const char *w = getenv("WAYLAND_DISPLAY");
    return (d && d[0]) || (w && w[0]);
}

/* 能否做真安全桌面: 需要空闲 VT + DRM/KMS (WSL2 的 vgem 无 output, 必然不行) */
static int has_secure_desktop_capability(void)
{
    /* /dev/dri/card0 存在且不是 vgem 才行 */
    struct stat st;
    if (stat("/dev/dri/card0", &st) != 0) return 0;
    char link[256];
    ssize_t n = readlink("/sys/class/drm/card0/device", link, sizeof(link) - 1);
    if (n <= 0) return 0;
    link[n] = '\0';
    if (strstr(link, "vgem")) return 0;     /* WSL2 虚拟 GPU: 无 KMS output */
    /* 还需能 chvt (要 root + 空闲 VT). 保守: 只报能力, 失败会回退 */
    return getuid() == 0 ? 1 : 0;
}

wnt_warn_kind_t wnt_warn_capability(void)
{
    if (has_secure_desktop_capability()) return WNT_WARN_SECURE_DT;
    if (has_display())                  return WNT_WARN_GRAB;
    if (has_controlling_tty())          return WNT_WARN_TTY;
    return WNT_WARN_STDERR;
}

const char *wnt_warn_kind_str(wnt_warn_kind_t k)
{
    switch (k) {
    case WNT_WARN_NONE:      return "无";
    case WNT_WARN_TTY:       return "终端强确认";
    case WNT_WARN_GRAB:      return "全屏弹窗 (grab)";
    case WNT_WARN_SECURE_DT: return "安全桌面 (VT 隔离)";
    case WNT_WARN_STDERR:    return "文本输出";
    }
    return "未知";
}

/* ---- 未签名告知 ----
 * USER_MODE: 有"仍然运行"按钮 (用户决策, 一次性放行本文件)
 * KERNEL_MODE: 不给允许按钮 (唯一放行是 winecfg, 在本函数前已检查过)
 *
 * 分级: SECURE_DT (真机+非vgem+root) > GRAB (有 DISPLAY) > TTY > STDERR
 * WSL2 因 vgem 必然落到 TTY/STDERR.
 *
 * 返回: 1 = 用户选"仍然运行", 0 = 拒绝 */
static int prompt_unsigned(const char *path, const wnt_sign_info_t *si,
                           wnt_class_t cls)
{
    const char *reason = wnt_sign_str(si->result);
    wnt_warn_kind_t kind = wnt_warn_capability();
    int can_runanyway = (cls == WNT_CLASS_USER);

    /* ---- TTY: 真交互 ---- */
    if (kind == WNT_WARN_TTY) {
        FILE *t = fopen("/dev/tty", "r+");
        if (t) {
            fprintf(t,
                "\n"
                "\u250c\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500"
                "\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2510\n"
                "\u2502  \u26a0  Windows 安全中心 \u2014 驱动程序未经签名                \u2502\n"
                "\u251c\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500"
                "\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2524\n"
                "\u2502  此驱动程序未经有效的 Microsoft 数字签名验证。           \u2502\n"
                "\u2502                                                      \u2502\n"
                "\u2502  原因  : %-44s \u2502\n"
                "\u2502  发布者: %-44s \u2502\n"
                "\u2502  文件  : %-46.46s \u2502\n"
                "\u2502  SHA256: %.38s\u2026 \u2502\n"
                "\u2502                                                      \u2502\n"
                "\u2502  运行环境: %-42s \u2502\n"
                "\u2502  %-52s \u2502\n"
                "\u251c\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500"
                "\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2524\n",
                reason,
                si->signer[0] ? si->signer : "(未知)",
                path ? path : "(null)",
                si->sha256,
                can_runanyway ? "用户态驱动运行时 (Ring 3)" : "内核态驱动 (Ring 0)",
                can_runanyway ? "风险: 等同普通程序, 无法越权访问宿主。"
                              : "风险: 可读写宿主全部内存, 不予放行。");
            if (can_runanyway) {
                fprintf(t,
                    "\u2502   [1] 仍然运行 (仅本次)   [2] 不运行 (默认)              \u2502\n"
                    "\u2514\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500"
                    "\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2518\n"
                    "请选择 [1/2]: ");
                fflush(t);
                char line[16];
                int choice = 0;
                if (fgets(line, sizeof(line), t))
                    choice = (line[0] == '1');
                fclose(t);
                WNT_LOG2("wine_nt_policy: user chose %s via /dev/tty\n",
                         choice ? "run anyway" : "deny");
                return choice;
            }
            fprintf(t,
                "\u2502  已阻止。唯一放行途径: winecfg \u2192 Driver Runtime \u2192       \u2502\n"
                "\u2502  Allow unsigned drivers                                   \u2502\n"
                "\u2514\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500"
                "\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2518\n\n");
            fflush(t);
            fclose(t);
            WNT_LOG2("wine_nt_policy: kernel-mode denied via /dev/tty\n");
            return 0;
        }
    }

    /* ---- 兜底: stderr. 静默模式下也输出 (安全决策不可被静默).
     * 但若用户已用 ENV 表达"仍然运行", 就直接放行不再刷提示. ---- */
    if (can_runanyway) {
        const char *ra = getenv("WINE_NT_RUN_ANYWAY");
        if (ra && (ra[0] == '1' || ra[0] == 'y' || ra[0] == 'Y')) {
            WNT_LOG1("wine_nt_policy: user-mode run-anyway via env (no prompt)\n");
            return 1;
        }
    }

    fprintf(stderr,
            "\n[wnt] \u26a0 Windows 安全中心 \u2014 驱动程序未经签名\n"
            "[wnt]   原因  : %s\n"
            "[wnt]   发布者: %s\n"
            "[wnt]   文件  : %s\n"
            "[wnt]   SHA256: %s\n"
            "[wnt]   环境  : %s\n"
            "[wnt]   风险  : %s\n",
            reason,
            si->signer[0] ? si->signer : "(未知)",
            path ? path : "(null)",
            si->sha256,
            can_runanyway ? "用户态驱动运行时 (Ring 3)" : "内核态驱动 (Ring 0)",
            can_runanyway ? "等同普通程序, 无法越权访问宿主"
                          : "可读写宿主全部内存, 不予放行");
    if (can_runanyway) {
        fprintf(stderr,
            "[wnt]   选择  : 设 WINE_NT_RUN_ANYWAY=1 放行本次 (仅此文件)\n"
            "[wnt]           winecfg \u2192 Driver Runtime \u2192 Allow unsigned drivers\n\n");
    } else {
        fprintf(stderr,
            "[wnt]   处置  : 已阻止. 唯一放行: winecfg \u2192 Driver Runtime \u2192\n"
            "[wnt]           Allow unsigned drivers\n\n");
    }
    fflush(stderr);

    /* stderr 无交互能力: 用 ENV 作为"仍然运行"的表达 (避免阻塞无头环境) */
    if (can_runanyway) {
        const char *ra = getenv("WINE_NT_RUN_ANYWAY");
        return ra && (ra[0] == '1' || ra[0] == 'y' || ra[0] == 'Y');
    }
    return 0;
}

/* ---- session 一次性白名单 (仅 USER_MODE 有意义) ---- */

/* 哈希槽: 用 sys_path 的简单散列做 key, 冲突放行多个也无碍 (本就是低风险层) */
#define SESSION_SLOTS 16
static struct {
    uint64_t hash;
    int    used;
} g_session[SESSION_SLOTS];

void wnt_policy_session_allow(const char *sys_path)
{
    if (!sys_path) return;
    uint64_t h = 1469598103934665603ULL;   /* FNV-1a */
    for (const char *p = sys_path; *p; p++) {
        h ^= (unsigned char)*p;
        h *= 1099511628211ULL;
    }
    uint32_t slot = (uint32_t)(h % SESSION_SLOTS);
    g_session[slot].hash = h;
    g_session[slot].used = 1;
    WNT_LOG2("wine_nt_policy: session-allow %s (slot %u)\n", sys_path, slot);
}

int wnt_policy_session_allowed(const char *sys_path)
{
    if (!sys_path) return 0;
    uint64_t h = 1469598103934665603ULL;
    for (const char *p = sys_path; *p; p++) {
        h ^= (unsigned char)*p;
        h *= 1099511628211ULL;
    }
    uint32_t slot = (uint32_t)(h % SESSION_SLOTS);
    return g_session[slot].used && g_session[slot].hash == h;
}

/* ---- 主决策 ----
 *
 * class == WNT_CLASS_USER:
 *   签名有效                     -> 放行
 *   AllowUnsigned=1              -> 放行
 *   session 白名单命中            -> 放行 (用户刚点过"仍然运行")
 *   否则弹窗 (有"仍然运行"按钮)   -> 用户选择
 *
 * class == WNT_CLASS_KERNEL:
 *   签名有效                     -> 放行
 *   AllowUnsigned=1              -> 放行
 *   否则弹窗 (无"仍然运行"按钮)   -> 恒拒绝
 */
int wnt_policy_load_driver_ex(const char *sys_path, wnt_class_t cls,
                              wnt_policy_result_t *out)
{
    if (out) {
        out->allowed  = 0;
        out->warn_kind = WNT_WARN_NONE;
        out->available = 0;
    }
    if (!sys_path) return WNT_POLICY_ERR_IO;

    /* 1. 签名评估 */
    wnt_sign_info_t si;
    wnt_sign_result_t sr = wnt_sign_evaluate(sys_path, &si);

    if (sr == WNT_SIGN_OK) {
        WNT_LOG1("wine_nt_policy: %s signed by '%s' — allowed\n",
                 sys_path, si.signer);
        if (out) { out->allowed = 1; out->warn_kind = WNT_WARN_NONE; }
        return WNT_POLICY_OK;
    }

    /* 2. AllowUnsigned (winecfg 永久白名单, 两级都认) */
    if (wnt_policy_allow_unsigned()) {
        WNT_LOG1("wine_nt_policy: %s unsigned (%s) but AllowUnsigned=1 — allowed\n",
                 sys_path, wnt_sign_str(sr));
        if (out) { out->allowed = 1; out->warn_kind = WNT_WARN_NONE; }
        return WNT_POLICY_OK;
    }

    /* 3. session 白名单 (仅 USER_MODE; "仍然运行"一次性放行) */
    if (cls == WNT_CLASS_USER && wnt_policy_session_allowed(sys_path)) {
        WNT_LOG1("wine_nt_policy: %s in session allow-list — allowed\n", sys_path);
        if (out) { out->allowed = 1; out->warn_kind = WNT_WARN_NONE; }
        return WNT_POLICY_OK;
    }

    /* 4. 弹窗告知. 无 TTY 交互时 stderr 版用 ENV 表达"仍然运行". */
    int user_allowed = prompt_unsigned(sys_path, &si, cls);

    if (user_allowed && cls == WNT_CLASS_USER) {
        wnt_policy_session_allow(sys_path);
        if (out) {
            out->allowed  = 1;
            out->warn_kind = wnt_warn_capability();
            out->available = 1;
        }
        return WNT_POLICY_OK;
    }

    if (out) {
        out->allowed  = 0;
        out->warn_kind = wnt_warn_capability();
        out->available = 1;
    }
    WNT_LOG1("wine_nt_policy: %s rejected (class=%s)\n", sys_path,
             cls == WNT_CLASS_USER ? "user" : "kernel");
    return WNT_POLICY_DENIED;
}

int wnt_policy_load_driver(const char *sys_path, wnt_policy_result_t *out)
{
    /* 兼容旧签名: 当前 Ring3 runtime 就是 USER_MODE */
    return wnt_policy_load_driver_ex(sys_path, WNT_CLASS_USER, out);
}
