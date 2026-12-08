/* wntdrv.c - winecfg "Driver Runtime" property page
 *
 * 暴露 wine_nt 驱动运行时的用户可调项:
 *   - Allow unsigned drivers   (未签名驱动放行, 等价 Windows testsigning)
 *   - Log verbosity            (静默 / 错误 / 全部)
 *   - Trust store              (展示当前内嵌的信任根, 只读)
 *
 * 持久化 (与 dlls/ntdll/unix/wine_nt_policy.c 的读取约定一致):
 *   %HOME%/.wine/wine_nt_allow_unsigned     存在 = 允许
 *   %HOME%/.wine/wine_nt_debug_level        内容 "0"/"1"/"2" (对应 WINE_NT_DEBUG)
 *
 * 二期可改为直接写注册表 (需 wineserver RPC); 文件标记足以让策略层工作.
 */
#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "winecfg.h"
#include "resource.h"

/* 与 wine_nt_policy.c 的 allow-unsigned 文件约定一致 */
static const char allow_rel[] = ".wine\\wine_nt_allow_unsigned";
static const char log_rel[]   = ".wine\\wine_nt_debug_level";

/* 把 "C:\users\xxx" 形式的路径翻成宿主持有的 .wine 目录.
 * winecfg 跑在 Wine 内, 用 SHGetFolderPath 拿 Application Data 不一定对应
 * 宿主的 $HOME/.wine; 直接读 WINEPREFIX 的 unix 侧更可靠. */
static void get_flag_path(char *out, size_t out_sz, const char *suffix)
{
    const char *prefix = getenv("WINEPREFIX");
    if (!prefix || !prefix[0]) prefix = "C:\\users\\wine";
    snprintf(out, out_sz, "%s\\%s", prefix, suffix);
}

static int flag_file_exists(const char *suffix)
{
    char path[MAX_PATH];
    get_flag_path(path, sizeof(path), suffix);
    DWORD attr = GetFileAttributesW_wrap(path);
    return attr != INVALID_FILE_ATTRIBUTES;
}

/* 避免直接依赖宽字符 API: 走 ANSI 拼路径再转宽 (winecfg 其余代码用 W, 这里简化) */
static int my_flag_exists(const char *suffix)
{
    char path[MAX_PATH];
    get_flag_path(path, sizeof(path), suffix);
    WCHAR wpath[MAX_PATH];
    MultiByteToWideChar_wrap(path, wpath, MAX_PATH);
    DWORD attr = GetFileAttributesW(wpath);
    return attr != INVALID_FILE_ATTRIBUTES && attr != INVALID_FILE_ATTRIBUTES;
}

static void set_flag(const char *suffix, int create)
{
    char path[MAX_PATH];
    get_flag_path(path, sizeof(path), suffix);
    if (create) {
        HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    } else {
        DeleteFileA(path);
    }
}

/* 日志等级文件 */
static int get_log_level(void)
{
    char path[MAX_PATH];
    get_flag_path(path, sizeof(path), log_rel);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int v = 0;
    if (fscanf(f, "%d", &v) != 1) v = 0;
    fclose(f);
    return v;
}

static void set_log_level(int v)
{
    char path[MAX_PATH];
    get_flag_path(path, sizeof(path), log_rel);
    if (v <= 0) { DeleteFileA(path); return; }
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "%d\n", v);
    fclose(f);
}

/* ---- Dialog proc ---- */
INT_PTR CALLBACK
WNTDrvDlgProc(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    switch (uMsg) {
    case WM_INITDIALOG:
    {
        /* Allow unsigned drivers checkbox */
        CheckDlgButton(hDlg, IDC_WNT_ALLOW_UNSIGNED,
                       flag_file_exists(allow_rel) ? BST_CHECKED : BST_UNCHECKED);

        /* Log verbosity combo: 0=silent 1=error 2=full */
        HWND combo = GetDlgItem(hDlg, IDC_WNT_LOG_LEVEL);
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"静默 (默认)");
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"错误");
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"全部 (等价 -D)");
        SendMessageW(combo, CB_SETCURSEL, get_log_level(), 0);
        return TRUE;
    }

    case WM_NOTIFY:
    {
        LPNMHDR lpnm = (LPNMHDR)lParam;
        if (lpnm->code == PSN_APPLY) {
            set_flag(allow_rel,
                     IsDlgButtonChecked(hDlg, IDC_WNT_ALLOW_UNSIGNED) == BST_CHECKED);
            HWND combo = GetDlgItem(hDlg, IDC_WNT_LOG_LEVEL);
            int sel = (int)SendMessageW(combo, CB_GETCURSEL, 0, 0);
            set_log_level(sel);
            return TRUE;
        }
        return FALSE;
    }

    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED &&
            LOWORD(wParam) == IDC_WNT_ALLOW_UNSIGNED) {
            PropSheet_Changed(GetParent(hDlg), hDlg);
            return TRUE;
        }
        if (HIWORD(wParam) == CBN_SELCHANGE &&
            LOWORD(wParam) == IDC_WNT_LOG_LEVEL) {
            PropSheet_Changed(GetParent(hDlg), hDlg);
            return TRUE;
        }
        return FALSE;
    }
    return FALSE;
}