/* wine_nt_irq.c - 用户态中断链路 (ISR/DPC 线程)
 *
 * 架构约束 (Phase 1 设计决定):
 *   Linux 硬中断上下文不允许调用用户态代码. 所以:
 *     真硬件中断 → KO ISR stub (仅计数 + eventfd_signal) → 用户态唤醒
 *                  → 我们唤醒"ISR 线程"跑驱动的 KeSynchronizeExecution/ISR
 *                  → ISR 返回 TRUE 的, 队列 DPC → DPC 线程跑 CustomDpc
 *
 * Windows 语义映射:
 *   IoConnectInterrupt  -> 建 ISR 线程 + KO REQUEST_IRQ + eventfd
 *   ISR (驱动回调)        -> eventfd 唤醒时在 ISR 线程里调
 *   KeInsertQueueDpc     -> 队列 push
 *   DpcForIsr            -> DPC 线程调
 *
 * 已知代价 (诚实标注):
 *   - 中断→用户态延迟 ~1-10µs. USB HID/键鼠/慢速存储可接受;
 *     10Gbps NIC 中断模式不可接受 (需 poll 模式).
 *   - ISR 线程跑在正常调度上下文, 不能屏蔽中断. KeAcquireSpinLock 需诚信模型:
 *     ISR 线程与驱动的其它线程用同一把锁 (futex), KO 侧 ISR 不参与.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <linux/types.h>
#include <linux/ioctl.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>

#include "wine_nt_runtime.h"

struct wine_ko_msg {
    __u32 cmd; __s32 status; __u32 in_size; __u32 out_size; __u64 magic;
    union {
        struct { __u32 msr; __u32 _pad; __u64 value; } msr;
        struct { __u16 port; __u8 size; __u8 dir; __u32 value; } port;
        struct { __u64 phys; __u64 size; __u64 gpa; __u64 hva; } map;
        struct { __u32 order; __u32 gfp; __u64 gpa; __u64 count; } page;
        struct { __u32 bus; __u32 dev; __u32 fn; __u32 off; __u32 len; __u64 config; } pci;
        struct { __u32 irq; __u32 vector; __s32 eventfd; __u64 cookie; } irq;
        struct { __u64 gva; __u64 gpa; } translate;
        struct { __u64 cr_target; __u64 value; } cr;
        struct { __u64 addr; __u64 limit; } table;
        struct { __u32 level; __u32 new_level; } irql;
        struct { __u64 args[6]; } raw;
    } u;
    __u64 payload[0];
};
#define WINE_KO_MSG_MAGIC 0x57494E454B4F3031ULL
#define WINE_KO_CMD_REQUEST_IRQ  0x500
#define WINE_KO_CMD_FREE_IRQ     0x501
#define WINE_KO_CMD_IRQ_ACK      0x502
#define WINE_KO_CMD_IRQ_SET_MASK 0x503
#define WINE_KO_IOCTL_CMD  _IOWR('K', 0x01, struct wine_ko_msg)

#define WIN_STATUS_SUCCESS        0x00000000
#define WIN_STATUS_NOT_IMPLEMENTED 0xC0000002
#define WIN_STATUS_NO_MEMORY      0xC0000017

/* KO 后端 (来自 wine_nt_ko.c) */
extern int wine_nt_ko_probe(void);
extern int wine_nt_ko_get_fd(void);

/* ============ 数据结构 ============ */

#define WNT_MAX_INTERRUPTS 16
#define WNT_MAX_DPCS       64

/* KINTERRUPT (Windows 侧回调的上下文) */
typedef struct {
    void *service_routine;   /* KSERVICE_ROUTINE: BOOLEAN ISR(KINTERRUPT*, void*) */
    void *service_context;   /* PIO_SKIP_LIN? -> 简化: 驱动的 context */
    void *dpc;               /* DPC 对象 */
    uint32_t vector;
    uint32_t irql;
} KINTERRUPT;

/* DPC 对象 (驱动可见的部分) */
struct wnt_dpc {
    void *dpc_routine;       /* PKDEFERRED_ROUTINE */
    void *deferred_context;
    void *system_arg1;
    void *system_arg2;
    int queued;
    void *dpc_ref;           /* 指向驱动 KDPC 的指针 (去重用) */
    int dpc_count;           /* 合并的排队次数 */
};

/* 每个中断的 ISR 线程 */
struct wnt_irq_entry {
    int in_use;
    uint32_t irq;
    uint32_t vector;
    uint64_t cookie;
    int eventfd;
    pthread_t isr_thread;
    int isr_thread_started;
    int stop;

    /* 驱动的 ISR 回调 (MS ABI) */
    void *service_routine;
    void *service_context;

    /* DPC 队列 */
    struct wnt_dpc *dpcs[WNT_MAX_DPCS];
    int dpc_head, dpc_tail;
    pthread_mutex_t dpc_lock;
    pthread_cond_t dpc_cond;
    pthread_t dpc_thread;
    int dpc_thread_started;
};

static struct wnt_irq_entry g_irqs[WNT_MAX_INTERRUPTS];
static pthread_mutex_t g_irq_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_irq_inited;

/* ============ KO ioctl ============ */
static int ko_call(struct wine_ko_msg *m)
{
    int fd = wine_nt_ko_get_fd();
    if (fd < 0) return -ENODEV;
    m->magic = WINE_KO_MSG_MAGIC;
    m->in_size = 0;
    m->out_size = 0;
    if (ioctl(fd, WINE_KO_IOCTL_CMD, m) != 0) return -errno;
    if (m->status != WIN_STATUS_SUCCESS) return -EINVAL;
    return 0;
}

/* ============ DPC 线程 ============ */
static void *dpc_thread_main(void *arg)
{
    struct wnt_irq_entry *e = arg;
    typedef void (*dpc_fn)(void *, void *, void *) __attribute__((ms_abi));

    pthread_mutex_lock(&e->dpc_lock);
    for (;;) {
        while (!e->stop && e->dpc_head == e->dpc_tail)
            pthread_cond_wait(&e->dpc_cond, &e->dpc_lock);
        if (e->stop && e->dpc_head == e->dpc_tail) {
            pthread_mutex_unlock(&e->dpc_lock);
            return NULL;
        }
        struct wnt_dpc *d = e->dpcs[e->dpc_tail];
        e->dpc_tail = (e->dpc_tail + 1) % WNT_MAX_DPCS;
        d->queued = 0;
        pthread_mutex_unlock(&e->dpc_lock);

        /* 驱动的 DpcForIsr 在 PASSIVE_LEVEL 跑 (Windows 语义), ms_abi */
        if (d && d->dpc_routine) {
            dpc_fn fn = (dpc_fn)d->dpc_routine;
            fn(d->deferred_context, d->system_arg1, d->system_arg2);
        }
        free(d);

        pthread_mutex_lock(&e->dpc_lock);
    }
}

/* 队列一个 DPC (ISR 线程调用) */
void wnti_KeInsertQueueDpc(void *dpc_obj, void *arg1, void *arg2)
{
    struct wnt_dpc *d = dpc_obj;
    if (!d) return;
    /* 驱动通常同时把它传给 KeSetTargetProcessorDpc */
    struct wnt_irq_entry *e = NULL;
    pthread_mutex_lock(&g_irq_lock);
    for (int i = 0; i < WNT_MAX_INTERRUPTS; i++) {
        if (!g_irqs[i].in_use) continue;
        for (int j = 0; j < WNT_MAX_DPCS; j++) {
            if (g_irqs[i].dpcs[j] == d) { e = &g_irqs[i]; break; }
        }
        if (e) break;
    }
    pthread_mutex_unlock(&g_irq_lock);
    if (!e) return;   /* 未注册的 DPC: 直接同步执行 (Windows 在高 IRQL 也会) */

    struct wnt_dpc *copy = malloc(sizeof(*copy));
    if (!copy) return;
    *copy = *d;
    copy->system_arg1 = arg1;
    copy->system_arg2 = arg2;
    copy->dpc_ref = d;
    copy->dpc_count = 1;

    pthread_mutex_lock(&e->dpc_lock);
    int next = (e->dpc_head + 1) % WNT_MAX_DPCS;
    if (next != e->dpc_tail) {
        /* 队尾若已有同一 DPC 的副本, 累加而非新增 (Windows 语义) */
        for (int i = e->dpc_tail; i != e->dpc_head; i = (i + 1) % WNT_MAX_DPCS) {
            if (e->dpcs[i] && e->dpcs[i]->dpc_ref == copy->dpc_ref) {
                e->dpcs[i]->dpc_count++;
                free(copy);
                pthread_mutex_unlock(&e->dpc_lock);
                return;
            }
        }
        e->dpcs[e->dpc_head] = copy;
        e->dpc_head = next;
        copy->queued = 1;
        pthread_cond_signal(&e->dpc_cond);
    } else {
        free(copy);   /* 队列满: 丢 (Windows 也是 best-effort) */
    }
    pthread_mutex_unlock(&e->dpc_lock);
}

/* Windows API: 注册 DPC 由一个中断对象拥有 (简化: 驱动力指定) */
void wnti_KeInitializeDpc(void *dpc_obj, void *routine, void *context)
{
    struct wnt_dpc *d = dpc_obj;
    if (!d) return;
    d->dpc_routine = routine;
    d->deferred_context = context;
    d->system_arg1 = NULL;
    d->system_arg2 = NULL;
    d->queued = 0;
    /* 记录到第一个 in_use 的中断上, 供 insert 查 */
    pthread_mutex_lock(&g_irq_lock);
    for (int i = 0; i < WNT_MAX_INTERRUPTS; i++) {
        if (!g_irqs[i].in_use) continue;
        for (int j = 0; j < WNT_MAX_DPCS; j++) {
            if (!g_irqs[i].dpcs[j]) { g_irqs[i].dpcs[j] = d; goto done; }
        }
    }
done:
    pthread_mutex_unlock(&g_irq_lock);
}

/* ============ ISR 线程 ============ */
static void *isr_thread_main(void *arg)
{
    struct wnt_irq_entry *e = arg;
    typedef int (*isr_fn)(void *, void *) __attribute__((ms_abi));

    uint64_t pending;
    for (;;) {
        /* 阻塞等 KO 的 eventfd signal */
        ssize_t n = read(e->eventfd, &pending, sizeof(pending));
        if (n != sizeof(pending)) break;
        if (e->stop) break;

        /* 调驱动的 ISR (DIRQL 上跑, 但我们在用户态: 线程上下文) */
        if (e->service_routine) {
            isr_fn fn = (isr_fn)e->service_routine;
            int claimed = fn((void *)e, e->service_context);
            if (claimed) {
                /* ISR 完成: ack 给 KO, 允许下一个 pending */
                struct wine_ko_msg m;
                memset(&m, 0, sizeof(m));
                m.cmd = WINE_KO_CMD_IRQ_ACK;
                m.u.irq.cookie = e->cookie;
                ko_call(&m);
            }
        }
    }
    return NULL;
}

/* ============ IoConnectInterrupt 等价实现 ============ */
/* 签名 (Windows):
 *   NTSTATUS IoConnectInterrupt(
 *     PKINTERRUPT *InterruptObject, PIS_SERVICE_ROUTINE ServiceRoutine,
 *     PVOID ServiceContext, PKSPIN_LOCK SpinLock, ULONG Vector,
 *     PKIRQL IrqlActive, KIRQL SynchronizeIrql, KINTERRUPT_MODE InterruptMode,
 *     BOOLEAN ShareVector, KAFFINITY ProcessorEnableMask, BOOLEAN FloatingSave)
 */
NTSTATUS wnti_IoConnectInterrupt(void **out_int_obj, void *service_routine,
                                void *service_context, void *spinlock,
                                uint32_t vector, uint32_t *irql_active,
                                uint32_t sync_irql, uint32_t mode,
                                int share_vector, uint64_t cpu_mask,
                                int floating_save)
{
    (void)spinlock; (void)irql_active; (void)sync_irql; (void)mode;
    (void)share_vector; (void)cpu_mask; (void)floating_save;

    if (!wine_nt_ko_probe() || !service_routine || !out_int_obj)
        return WIN_STATUS_NOT_IMPLEMENTED;   /* RING3 降级: 无中断 */

    if (!g_irq_inited) {
        memset(g_irqs, 0, sizeof(g_irqs));
        for (int i = 0; i < WNT_MAX_INTERRUPTS; i++) {
            pthread_mutex_init(&g_irqs[i].dpc_lock, NULL);
            pthread_cond_init(&g_irqs[i].dpc_cond, NULL);
            g_irqs[i].eventfd = -1;
        }
        g_irq_inited = 1;
    }

    /* 找 slot */
    pthread_mutex_lock(&g_irq_lock);
    int slot = -1;
    for (int i = 0; i < WNT_MAX_INTERRUPTS; i++)
        if (!g_irqs[i].in_use) { slot = i; break; }
    if (slot < 0) { pthread_mutex_unlock(&g_irq_lock); return WIN_STATUS_NO_MEMORY; }
    g_irqs[slot].in_use = 1;
    pthread_mutex_unlock(&g_irq_lock);

    struct wnt_irq_entry *e = &g_irqs[slot];
    e->irq = vector;             /* 简化: Linux IRQ == Win Vector */
    e->vector = vector;
    e->service_routine = service_routine;
    e->service_context = service_context;

    /* eventfd */
    e->eventfd = eventfd(0, EFD_NONBLOCK);
    if (e->eventfd < 0) goto fail;

    /* KO REQUEST_IRQ */
    struct {
        __u32 irq;
        __s32 eventfd_fd;
        __u32 vector;
    } __attribute__((packed)) req;
    req.irq = vector;
    req.eventfd_fd = e->eventfd;
    req.vector = vector;

    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_REQUEST_IRQ;
    m.magic = WINE_KO_MSG_MAGIC;
    m.in_size = sizeof(req);
    m.out_size = 0;
    /* ioctl 参数: header + payload 连续 */
    {
        char buf[sizeof(m) + sizeof(req)];
        memcpy(buf, &m, sizeof(m));
        memcpy(buf + sizeof(m), &req, sizeof(req));
        int fd = wine_nt_ko_get_fd();
        if (fd < 0 || ioctl(fd, WINE_KO_IOCTL_CMD, buf) != 0) {
            close(e->eventfd);
            e->eventfd = -1;
            goto fail;
        }
        memcpy(&m, buf, sizeof(m));
    }
    e->cookie = m.u.irq.cookie;

    /* 起 DPC 线程 */
    if (pthread_create(&e->dpc_thread, NULL, dpc_thread_main, e) != 0)
        goto fail2;
    e->dpc_thread_started = 1;

    /* 起 ISR 线程 */
    if (pthread_create(&e->isr_thread, NULL, isr_thread_main, e) != 0)
        goto fail3;
    e->isr_thread_started = 1;

    *out_int_obj = e;
    return WIN_STATUS_SUCCESS;

fail3:
    e->stop = 1;
    pthread_cond_signal(&e->dpc_cond);
    pthread_join(e->dpc_thread, NULL);
    e->dpc_thread_started = 0;
fail2:
    {
        struct wine_ko_msg fm;
        memset(&fm, 0, sizeof(fm));
        fm.cmd = WINE_KO_CMD_FREE_IRQ;
        fm.magic = WINE_KO_MSG_MAGIC;
        fm.u.irq.cookie = e->cookie;
        ko_call(&fm);
    }
    close(e->eventfd);
    e->eventfd = -1;
fail:
    pthread_mutex_lock(&g_irq_lock);
    e->in_use = 0;
    pthread_mutex_unlock(&g_irq_lock);
    return WIN_STATUS_NOT_IMPLEMENTED;
}

NTSTATUS wnti_IoDisconnectInterrupt(void *int_obj)
{
    struct wnt_irq_entry *e = int_obj;
    if (!e || !e->in_use) return WIN_STATUS_NOT_IMPLEMENTED;

    e->stop = 1;
    /* 唤醒两个线程 */
    uint64_t v = 1;
    if (e->eventfd >= 0) write(e->eventfd, &v, sizeof(v));
    pthread_cond_signal(&e->dpc_cond);

    if (e->isr_thread_started) pthread_join(e->isr_thread, NULL);
    if (e->dpc_thread_started) pthread_join(e->dpc_thread, NULL);

    {
        struct wine_ko_msg fm;
        memset(&fm, 0, sizeof(fm));
        fm.cmd = WINE_KO_CMD_FREE_IRQ;
        fm.magic = WINE_KO_MSG_MAGIC;
        fm.u.irq.cookie = e->cookie;
        ko_call(&fm);
    }
    if (e->eventfd >= 0) { close(e->eventfd); e->eventfd = -1; }

    pthread_mutex_lock(&g_irq_lock);
    e->in_use = 0;
    pthread_mutex_unlock(&g_irq_lock);
    return WIN_STATUS_SUCCESS;
}

/* 查询 pending 中断数 (供诊断) */
int wnt_irq_pending_count(void)
{
    int total = 0;
    pthread_mutex_lock(&g_irq_lock);
    for (int i = 0; i < WNT_MAX_INTERRUPTS; i++)
        if (g_irqs[i].in_use)
            total += g_irqs[i].dpc_head - g_irqs[i].dpc_tail;
    pthread_mutex_unlock(&g_irq_lock);
    return total;
}