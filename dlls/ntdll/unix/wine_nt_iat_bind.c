/* iat_bind.c - 导入表绑定实现 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "wine_nt_iat_bind.h"
#include "wine_nt_log.h"

int g_iat_stub_log = 1;

#define MAX_STUB_ENTRIES 128
static struct iat_stub_stat g_stubs[MAX_STUB_ENTRIES];
static int g_stubs_n;

/* stub trampoline 池 (RWX) */
#define STUB_POOL_SIZE  (64 * 1024)
static unsigned char *g_stub_pool;
static size_t g_stub_used;
static size_t g_stub_capacity;

/* mov rax, imm32 ; ret  ->  48 B8 <imm64> C3  或  48 C7 C0 <imm32> C3 */
static void *stub_alloc(unsigned long long rax_value)
{
    if (!g_stub_pool) return NULL;
    if (g_stub_used + 16 > g_stub_capacity) return NULL;

    unsigned char *code = g_stub_pool + g_stub_used;
    /* mov rax, imm64 : 48 B8 xx xx xx xx xx xx xx xx */
    code[0] = 0x48;
    code[1] = 0xB8;
    memcpy(&code[2], &rax_value, 8);
    code[10] = 0xC3;    /* ret */
    g_stub_used += 11;
    return code;
}

int iat_bind(PE_IMAGE *img, pe_resolver_fn resolver, void *ud)
{
    int bound = 0;
    if (!img || !resolver) return 0;

    /* 只装一次 stub 池 */
    if (!g_stub_pool) {
        void *p = mmap(NULL, STUB_POOL_SIZE, PROT_READ|PROT_WRITE|PROT_EXEC,
                       MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return -1;
        g_stub_pool = p;
        g_stub_used = 0;
        g_stub_capacity = STUB_POOL_SIZE;
    }

    for (int i = 0; i < img->imports_count; i++) {
        PE_IMPORT *imp = &img->imports[i];
        for (int j = 0; j < imp->count; j++) {
            PE_IMPORT_FUNC *f = &imp->funcs[j];
            void *target = resolver(imp->dll_name, f->name, f->ordinal, ud);

            if (!target) {
                /* 未解析: 装 stub, 返回 STATUS_NOT_IMPLEMENTED (0xC0000002) */
                target = stub_alloc(0xC0000002ULL);
                if (target && f->name && g_stubs_n < MAX_STUB_ENTRIES) {
                    g_stubs[g_stubs_n].name  = strdup(f->name);
                    g_stubs[g_stubs_n].count = 0;
                    g_stubs_n++;
                }
                if (g_iat_stub_log && f->name)
                    WNT_LOG2("[iat] STUB   %s!%s -> STATUS_NOT_IMPLEMENTED\n",
                            imp->dll_name, f->name);
            } else if (g_iat_stub_log && f->name) {
                WNT_LOG2("[iat] BOUND  %s!%s -> %p\n",
                        imp->dll_name, f->name, target);
            }

            if (target && f->iat_slot) {
                *f->iat_slot = target;
                bound++;
            }
        }
    }
    return bound;
}

int iat_get_stub_stats(struct iat_stub_stat *out, int max)
{
    int n = g_stubs_n < max ? g_stubs_n : max;
    for (int i = 0; i < n; i++)
        out[i] = g_stubs[i];
    return n;
}

/* ---- 内置 resolver: 查 NT API 表 ---- */
struct nt_api_entry {
    const char *dll;
    const char *name;
    void *fn;
};
extern struct nt_api_entry g_nt_api_table[];
extern int g_nt_api_table_size;

void *iat_bind_default_resolver(const char *dll, const char *name, uint64_t ordinal, void *ud)
{
    (void)dll; (void)ordinal; (void)ud;
    if (!name) return NULL;
    for (int i = 0; i < g_nt_api_table_size; i++) {
        if (g_nt_api_table[i].name && strcmp(g_nt_api_table[i].name, name) == 0)
            return g_nt_api_table[i].fn;
    }
    return NULL;
}
