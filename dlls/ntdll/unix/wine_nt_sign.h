/* wine_nt_sign.h - PE Authenticode 签名验证
 *
 * 流程: PE Security Directory -> WIN_CERTIFICATE -> PKCS#7 SignedData
 *       -> 证书链 -> 内嵌微软信任根 -> Authenticode 哈希比对
 *
 * 决策 API:
 *   wnt_sign_evaluate(path, &result)
 *     -> WNT_SIGN_OK            有效 Microsoft 链签名
 *     -> WNT_SIGN_UNSIGNED      无证书表 (未签名)
 *     -> WNT_SIGN_BAD_CHAIN     有证书但链不到受信任根 / 哈希不符
 *     -> WNT_SIGN_SELF_SIGNED   自签名 (链长度 1)
 *     -> WNT_SIGN_ERR_IO        读文件失败
 */
#ifndef WINE_NT_SIGN_H
#define WINE_NT_SIGN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 签名判定结果 */
typedef enum {
    WNT_SIGN_OK            = 0,   /* 有效签名, 链到内嵌信任根, 哈希匹配 */
    WNT_SIGN_UNSIGNED      = 1,   /* 无 Security Directory */
    WNT_SIGN_BAD_CHAIN     = 2,   /* 有证书但校验失败 (链断/过期/哈希不符) */
    WNT_SIGN_SELF_SIGNED   = 3,   /* 自签名 (叶即根) */
    WNT_SIGN_ERR_IO        = 4,   /* 文件读失败 */
    WNT_SIGN_ERR_MEM       = 5,   /* 内存分配失败 */
    WNT_SIGN_ERR_PARSE     = 6,   /* PKCS#7 解析失败 */
} wnt_sign_result_t;

/* 详细结果 (供弹窗显示: 发布者/哈希/原因) */
typedef struct {
    wnt_sign_result_t result;
    char     sha256[65];        /* 文件 SHA256 (hex, 兼容 NULL 结尾) */
    char     signer[128];       /* 签名者 CN (取不到为空串) */
    char     issuer[128];       /* 签发者 CN */
    int      chain_depth;       /* 证书链深度 (0 = 无证书) */
    int      ms_endorsed;       /* 1 = 链到内嵌微软驱动签名根 */
    uint64_t file_size;
} wnt_sign_info_t;

/* 评估一个 PE 文件. 永不阻塞, 不抛异常. */
wnt_sign_result_t wnt_sign_evaluate(const char *path, wnt_sign_info_t *info);

/* 仅取 SHA256 (不验签, 快). 失败返回 -1. */
int wnt_sign_sha256(const char *path, char *out_hex /*>=65*/);

/* 结果 -> 人类可读的一句话 (中文, 供弹窗/日志) */
const char *wnt_sign_str(wnt_sign_result_t r);

/* 初始化内嵌信任根 (幂等, 首次 evaluate 时自动调) */
void wnt_sign_init(void);

#ifdef __cplusplus
}
#endif

#endif /* WINE_NT_SIGN_H */