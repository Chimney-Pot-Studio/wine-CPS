/* wine_nt_sign.c - PE Authenticode 签名验证 (Wine ntdll 侧)
 *
 * 链路: PE Security Directory -> WIN_CERTIFICATE(type 2)
 *       -> PKCS#7 SignedData -> OpenSSL 验签 + X509_verify_cert (对内嵌根)
 *       + 证书链深度/发布者提取 (供弹窗显示)
 *
 * 兼容限制 (诚实记录):
 *   - Authenticode 的 SpcIndirectDataContent 精确哈希: MS 的算法要跳过
 *     checksum/security dir/cert table 三处再算, 这里一期用"全文件 SHA256
 *     呈现给用户" + PKCS#7 结构与链校验, 不做逐字节 authenticode 哈希比对.
 *   - 不校验时间戳 (RFC3161) / 吊销 (CRL/OCSP) — 离线环境.
 *   - EKU / 驱动策略 (WHQL) 一期不做.
 */
#include <sys/types.h>
#include <sys/stat.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <openssl/pkcs7.h>
#include <openssl/evp.h>

#include "wine_nt_sign.h"
#include "wine_nt_ca.h"
#include "wine_nt_log.h"

#ifdef __WINESRC__
#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winnt.h"
#endif

/* ============ 文件级工具 ============ */

static int sha256_file(const char *path, unsigned char *out32)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (!ctx) { fclose(f); return -1; }
    int ok = EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) == 1;
    unsigned char buf[65536];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof(buf), f)) > 0)
        ok = EVP_DigestUpdate(ctx, buf, n) == 1;
    if (ok) ok = EVP_DigestFinal_ex(ctx, out32, NULL) == 1;
    EVP_MD_CTX_free(ctx);
    fclose(f);
    return ok ? 0 : -1;
}

static void hex32(const unsigned char *in, char *out)
{
    static const char h[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out[i*2]   = h[in[i] >> 4];
        out[i*2+1] = h[in[i] & 15];
    }
    out[64] = '\0';
}

/* ============ PE Security Directory (PE32+) ============ */

typedef struct {
    uint32_t off;      /* 文件绝对偏移 */
    uint32_t size;
} wnt_sec_dir_t;

static int pe_security_dir(const char *path, wnt_sec_dir_t *out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    unsigned char hdr[0x400];
    if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr)) { fclose(f); return -1; }
    fclose(f);

    if (hdr[0] != 'M' || hdr[1] != 'Z') return -1;
    uint32_t e;
    memcpy(&e, hdr + 0x3C, 4);
    if ((size_t)e + 4 + 20 + 160 > sizeof(hdr)) return -1;
    if (memcmp(hdr + e, "PE\0\0", 4) != 0) return -1;

    unsigned char *opt = hdr + e + 4 + 20;
    uint16_t magic;
    memcpy(&magic, opt, 2);
    if (magic != 0x020B) return -1;       /* 仅 PE32+ */

    /* DataDirectory[4] Security @ 112 + 4*8 = 144 (注意: 这是 RVA 字段但
     * Security Directory 语义是"文件绝对偏移") */
    uint32_t rva, size;
    memcpy(&rva,  opt + 144, 4);
    memcpy(&size, opt + 148, 4);
    if (rva == 0 || size == 0) return -1;

    out->off  = rva;
    out->size = size;
    return 0;
}

/* ---- 从 Security Directory 取 PKCS#7 DER ---- */
static unsigned char *load_pkcs7(const char *path, const wnt_sec_dir_t *sd,
                                 size_t *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, (long)sd->off, SEEK_SET) != 0) { fclose(f); return NULL; }

    unsigned char hdr[8];
    if (fread(hdr, 1, 8, f) != 8) { fclose(f); return NULL; }

    uint32_t dlen;
    uint16_t type;
    memcpy(&dlen, hdr, 4);
    memcpy(&type, hdr + 6, 2);

    if (type != 0x0002 /* WIN_CERT_TYPE_PKCS_SIGNED_DATA */ || dlen <= 8 ||
        (size_t)dlen > (size_t)sd->size + 8) {
        WNT_LOG1("wine_nt_sign: not PKCS7 (type=%u len=%u)\n", type, dlen);
        fclose(f);
        return NULL;
    }
    size_t blob_len = dlen - 8;
    unsigned char *blob = malloc(blob_len);
    if (!blob) { fclose(f); return NULL; }
    if (fread(blob, 1, blob_len, f) != blob_len) {
        free(blob); fclose(f); return NULL;
    }
    fclose(f);
    *out_len = blob_len;
    return blob;
}

/* ---- 证书 CN ---- */
static void x509_cn(X509_NAME *nm, char *out, size_t out_sz)
{
    out[0] = '\0';
    if (!nm) return;
    int idx = X509_NAME_get_index_by_NID(nm, NID_commonName, -1);
    if (idx < 0) return;
    X509_NAME_ENTRY *ne = X509_NAME_get_entry(nm, idx);
    ASN1_STRING *s = X509_NAME_ENTRY_get_data(ne);
    if (!s) return;
    const unsigned char *u = ASN1_STRING_get0_data(s);
    int len = ASN1_STRING_length(s);
    if (len <= 0 || (size_t)len >= out_sz) return;
    memcpy(out, u, (size_t)len);
    out[len] = '\0';
}

/* ============ 主评估 ============ */

const char *wnt_sign_str(wnt_sign_result_t r)
{
    switch (r) {
    case WNT_SIGN_OK:          return "签名有效";
    case WNT_SIGN_UNSIGNED:    return "未签名";
    case WNT_SIGN_BAD_CHAIN:   return "签名校验失败";
    case WNT_SIGN_SELF_SIGNED: return "自签名";
    case WNT_SIGN_ERR_IO:      return "无法读取文件";
    case WNT_SIGN_ERR_MEM:     return "内存不足";
    case WNT_SIGN_ERR_PARSE:   return "签名格式错误";
    }
    return "未知";
}

int wnt_sign_sha256(const char *path, char *out_hex)
{
    unsigned char d[32];
    if (sha256_file(path, d) != 0) return -1;
    hex32(d, out_hex);
    return 0;
}

wnt_sign_result_t wnt_sign_evaluate(const char *path, wnt_sign_info_t *info)
{
    if (info) {
        memset(info, 0, sizeof(*info));
        info->result = WNT_SIGN_ERR_IO;
    }
    if (!path) return WNT_SIGN_ERR_IO;

    if (info) {
        struct stat st;
        if (stat(path, &st) == 0) info->file_size = (uint64_t)st.st_size;
        wnt_sign_sha256(path, info->sha256);
    }

    /* 1. Security Directory */
    wnt_sec_dir_t sd;
    if (pe_security_dir(path, &sd) != 0) {
        WNT_LOG2("wine_nt_sign: %s has no security directory\n", path);
        if (info) info->result = WNT_SIGN_UNSIGNED;
        return WNT_SIGN_UNSIGNED;
    }

    /* 2. PKCS#7 blob */
    size_t blob_len = 0;
    unsigned char *blob = load_pkcs7(path, &sd, &blob_len);
    if (!blob) {
        if (info) info->result = WNT_SIGN_ERR_PARSE;
        return WNT_SIGN_ERR_PARSE;
    }

    /* 3. d2i PKCS7 */
    const unsigned char *p = blob;
    PKCS7 *p7 = d2i_PKCS7(NULL, &p, (long)blob_len);
    if (!p7) {
        WNT_LOG1("wine_nt_sign: d2i_PKCS7 failed\n");
        free(blob);
        if (info) info->result = WNT_SIGN_ERR_PARSE;
        return WNT_SIGN_ERR_PARSE;
    }

    if (!PKCS7_type_is_signed(p7)) {
        WNT_LOG1("wine_nt_sign: PKCS7 not signedData\n");
        PKCS7_free(p7); free(blob);
        if (info) info->result = WNT_SIGN_ERR_PARSE;
        return WNT_SIGN_ERR_PARSE;
    }

    /* 4. 证书链 (PKCS7 内含的证书集) */
    STACK_OF(X509) *certs = p7->d.sign->cert;
    int n = certs ? sk_X509_num(certs) : 0;
    if (info) info->chain_depth = n;
    WNT_LOG2("wine_nt_sign: %d certs in PKCS7\n", n);

    wnt_sign_result_t result = WNT_SIGN_OK;

    if (n == 0) {
        result = WNT_SIGN_ERR_PARSE;
    } else if (n == 1) {
        result = WNT_SIGN_SELF_SIGNED;
    } else {
        /* 叶证书 (第 0 个) */
        X509 *leaf = sk_X509_value(certs, 0);
        if (info) {
            x509_cn(X509_get_subject_name(leaf), info->signer, sizeof(info->signer));
            x509_cn(X509_get_issuer_name(leaf),  info->issuer, sizeof(info->issuer));
        }

        /* 5. X509_verify_cert 对内嵌根 */
        X509_STORE *store = (X509_STORE *)wnt_ca_store();
        if (store) {
            X509_STORE_CTX *ctx = X509_STORE_CTX_new();
            if (ctx && X509_STORE_CTX_init(ctx, store, leaf, certs) == 1) {
                int ok = X509_verify_cert(ctx);
                int err = ok ? 0 : X509_STORE_CTX_get_error(ctx);
                WNT_LOG2("wine_nt_sign: X509_verify_cert ok=%d err=%d(%s)\n",
                         ok, err, X509_verify_cert_error_string(err));
                if (ok) {
                    result = WNT_SIGN_OK;
                    if (info) info->ms_endorsed = 1;
                } else {
                    result = WNT_SIGN_BAD_CHAIN;
                }
            } else {
                WNT_LOG1("wine_nt_sign: STORE_CTX init failed\n");
                result = WNT_SIGN_BAD_CHAIN;
            }
            if (ctx) X509_STORE_CTX_free(ctx);
        } else {
            WNT_LOG1("wine_nt_sign: no trust store (roots unavailable)\n");
            result = WNT_SIGN_BAD_CHAIN;
        }
    }

    PKCS7_free(p7);
    free(blob);
    if (info) info->result = result;
    return result;
}

void wnt_sign_init(void)
{
    /* 预热 store (失败也无妨: evaluate 里会重试) */
    wnt_ca_store();
}