/* wine_nt_ca.h - 内嵌微软信任根证书 (编译期注入)
 *
 * 不依赖宿主 /etc/ssl/certs (真机上未必有), 也避免发行版差异.
 * DER 形式内嵌, 运行时 d2i_X509 导入.
 *
 * 需要覆盖的根:
 *   1. Microsoft Windows Third Party PCA Root  (第三方驱动 CA 的根)
 *   2. Microsoft Root Certificate Authority 2011
 *   3. Microsoft Code Signing PCA (交叉根)
 *   4. Microsoft Windows Driver Verification RCA Root (Win10 驱动强制策略根)
 *   5. Microsoft EV ECC / RSA roots (EV 代码签名用)
 *
 * 生成方式 (拿到真证书后):
 *   openssl x509 -in root.crt -outform DER -out root.der
 *   xxd -i root.der > wine_nt_ca_roots.h
 */
#ifndef WINE_NT_CA_H
#define WINE_NT_CA_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 一个 DER 编码的受信任根 */
struct wnt_ca_cert {
    const char    *name;     /* 人类可读名 (日志/弹窗用) */
    const uint8_t *der;      /* DER 字节 */
    size_t         der_len;
};

/* 内嵌根证书表. 由 wine_nt_ca.c 定义 (DER 从 root.der 注入). */
extern const struct wnt_ca_cert wnt_ca_roots[];
extern const size_t wnt_ca_roots_count;

/* 从内嵌根构造的 X509_STORE (OpenSSL), 幂等创建.
 * 失败返回 NULL. 调用方持有引用 (进程级单例). */
void *wnt_ca_store(void);

#ifdef __cplusplus
}
#endif

#endif /* WINE_NT_CA_H */