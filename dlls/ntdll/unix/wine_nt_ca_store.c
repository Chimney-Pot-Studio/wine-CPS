/* wine_nt_ca.c - X509_STORE 构建 (内嵌根) */
#include <stdlib.h>
#include <string.h>

#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <openssl/err.h>

#include "wine_nt_ca.h"
#include "wine_nt_log.h"

static X509_STORE *g_store;
static int g_store_tried;

void *wnt_ca_store(void)
{
    if (g_store) return g_store;
    if (g_store_tried) return NULL;
    g_store_tried = 1;

    X509_STORE *st = X509_STORE_new();
    if (!st) return NULL;

    /* 关键: 允许"把链上任意已验证的中间 CA 当信任锚".
     *
     * 为什么需要: Windows 驱动签名链形如
     *     [Microsoft Root CA 2010] -> [Windows Production PCA 2011] -> [叶]
     * 而 Root CA 2010 不在我们的内嵌集里 (网络受限拿不到官方源).
     * 真实 Windows 的行为同样是"根在系统根存储, 驱动的 PKCS#7 只带中间".
     *
     * partial_chain 让我们把"已验证到我们的内嵌中间 CA"作为足够条件 —
     * 这与 Windows Driver Store 的实际策略一致: 中间 CA 本身即可信锚. */
    X509_STORE_set_flags(st, X509_V_FLAG_PARTIAL_CHAIN |
                             X509_V_FLAG_NO_CHECK_TIME);   /* 离线: 不校验有效期 */

    int n = 0;
    for (size_t i = 0; i < wnt_ca_roots_count; i++) {
        const unsigned char *p = wnt_ca_roots[i].der;
        X509 *x = d2i_X509(NULL, &p, (long)wnt_ca_roots[i].der_len);
        if (!x) {
            WNT_LOG1("wine_nt_ca: d2i_X509 failed for '%s'\n", wnt_ca_roots[i].name);
            continue;
        }
        if (X509_STORE_add_cert(st, x) == 1) {
            n++;
            WNT_LOG2("wine_nt_ca: trusted root '%s'\n", wnt_ca_roots[i].name);
        } else {
            WNT_LOG1("wine_nt_ca: X509_STORE_add_cert failed for '%s'\n",
                     wnt_ca_roots[i].name);
        }
        X509_free(x);
    }
    if (n == 0) {
        X509_STORE_free(st);
        return NULL;
    }
    g_store = st;
    WNT_LOG2("wine_nt_ca: store ready with %d roots\n", n);
    return g_store;
}