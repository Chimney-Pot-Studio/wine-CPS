/* wine_ko_client.h - Wine 用户态侧 KO 客户端库
 *
 * 封装 ioctl(/dev/wine_ko) 调用, 给 ntapi/ 层和测试用.
 * 头文件结构必须与内核侧 include/ioctl_proto.h 完全一致.
 */
#ifndef WINE_KO_CLIENT_H
#define WINE_KO_CLIENT_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

/* ============ 与 ioctl_proto.h 保持一致的部分 ============ */

#ifndef __KERNEL__
typedef uint8_t  __u8;
typedef uint16_t __u16;
typedef uint32_t __u32;
typedef uint64_t __u64;
typedef int32_t  __s32;
typedef int64_t  __s64;
#endif

#define WINE_KO_DEV_PATH "/dev/wine_ko"

/* NTSTATUS-style */
#define WIN_STATUS_SUCCESS                0x00000000
#define WIN_STATUS_UNSUCCESSFUL           0xC0000001
#define WIN_STATUS_NOT_IMPLEMENTED         0xC0000002
#define WIN_STATUS_INVALID_PARAMETER      0xC000000D
#define WIN_STATUS_NO_MEMORY              0xC0000017
#define WIN_STATUS_ACCESS_VIOLATION       0xC0000005
#define WIN_STATUS_NO_SUCH_DEVICE         0xC000000E

struct wine_ko_msg {
    __u32 cmd;
    __s32 status;
    __u32 in_size;
    __u32 out_size;
    __u64 magic;
    union {
        struct { __u32 msr; __u32 _pad; __u64 value; } msr;
        struct { __u16 port; __u8 size; __u8 dir; __u32 value; } port;
        struct { __u64 phys; __u64 size; __u64 gpa; __u64 hva; } map;
        struct { __u32 order; __u32 gfp; __u64 gpa; __u64 count; } page;
        struct { __u32 bus; __u32 dev; __u32 fn; __u32 off; __u32 len;
                 __u64 config; } pci;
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

/* commands (must match kernel side) */
#define WINE_KO_CMD_RDMSR            0x100
#define WINE_KO_CMD_WRMSR            0x101
#define WINE_KO_CMD_CPUID            0x102
#define WINE_KO_CMD_READ_CR          0x103
#define WINE_KO_CMD_WRITE_CR         0x104
#define WINE_KO_CMD_SIDT             0x105
#define WINE_KO_CMD_SGDT             0x106
#define WINE_KO_CMD_SLDT             0x107
#define WINE_KO_CMD_STR              0x108
#define WINE_KO_CMD_READ_TSC         0x109
#define WINE_KO_CMD_IN_PORT          0x200
#define WINE_KO_CMD_OUT_PORT         0x201
#define WINE_KO_CMD_IO_MAP           0x300
#define WINE_KO_CMD_IO_UNMAP         0x301
#define WINE_KO_CMD_ALLOC_PAGES      0x310
#define WINE_KO_CMD_FREE_PAGES       0x311
#define WINE_KO_CMD_ALLOC_CONTIG     0x320
#define WINE_KO_CMD_FREE_CONTIG      0x321
#define WINE_KO_CMD_DMA_ALLOC_COH    0x330
#define WINE_KO_CMD_DMA_FREE_COH     0x331
#define WINE_KO_CMD_MAP_TO_USER      0x340
#define WINE_KO_CMD_GVA_TO_GPA       0x350
#define WINE_KO_CMD_GET_PHYS_RANGES  0x360
#define WINE_KO_CMD_QUERY_SYS_MEM    0x370
#define WINE_KO_CMD_PCI_READ_CFG     0x400
#define WINE_KO_CMD_PCI_WRITE_CFG    0x401
#define WINE_KO_CMD_REQUEST_IRQ      0x500
#define WINE_KO_CMD_FREE_IRQ         0x501
#define WINE_KO_CMD_IRQ_ACK          0x502
#define WINE_KO_CMD_IRQ_SET_MASK     0x503
#define WINE_KO_CMD_GET_PENDING_IRQ  0x504

#define WINE_KO_MAGIC 'K'
#define WINE_KO_IOCTL_CMD   _IOWR(WINE_KO_MAGIC, 0x01, struct wine_ko_msg)
#define WINE_KO_PROTO_VERSION 1

struct wine_ko_info {
    __u32 version;
    __u32 page_shift;
    __u64 page_mask;
    __u64 max_gpa;
    __u32 has_eventfd;
    __u32 has_mmio;
    __u32 has_dma_coherent;
    __u32 num_cpus;
    __u64 kernel_release;
    __u32 kmod_version[4];
};

struct wine_ko_sys_mem {
    __u64 total_phys_bytes;
    __u64 available_phys_bytes;
    __u64 num_phys_ranges;
};

/* ============ 客户端 API ============ */

/* 打开/关闭 KO 设备 */
static inline int wine_ko_open(void)
{
    int fd = open(WINE_KO_DEV_PATH, O_RDWR);
    if (fd < 0)
        return -errno;
    return fd;
}
static inline void wine_ko_close(int fd)
{
    if (fd >= 0)
        close(fd);
}

/* 通用 ioctl (header + optional payload in/out).
 * in/out buffers are user-allocated and must live for the call duration.
 * Returns 0 on success (msg->status == WIN_STATUS_SUCCESS), negative on error. */
static inline int wine_ko_call(int fd, struct wine_ko_msg *m,
                                void *in_buf, __u32 in_size,
                                void *out_buf, __u32 out_size)
{
    void *arg;
    size_t total;
    int rc;

    m->magic = WINE_KO_MSG_MAGIC;
    m->in_size = in_size;
    m->out_size = out_size;

    total = sizeof(*m);
    if (in_size > out_size) total += in_size;
    else total += out_size;

    arg = malloc(total);
    if (!arg)
        return -ENOMEM;

    memcpy(arg, m, sizeof(*m));
    if (in_size && in_buf)
        memcpy((char *)arg + sizeof(*m), in_buf, in_size);

    rc = ioctl(fd, WINE_KO_IOCTL_CMD, arg);
    if (rc < 0) {
        free(arg);
        return -errno;
    }

    /* copy back */
    memcpy(m, arg, sizeof(*m));
    if (out_size && out_buf)
        memcpy(out_buf, (char *)arg + sizeof(*m), out_size);

    free(arg);
    return 0;
}

/* ---- 特权指令 ---- */
static inline int wine_ko_rdmsr(int fd, __u32 msr, __u64 *out)
{
    struct wine_ko_msg m;
    int rc;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_RDMSR;
    m.u.msr.msr = msr;
    rc = wine_ko_call(fd, &m, NULL, 0, NULL, 0);
    if (!rc) *out = m.u.msr.value;
    return rc;
}
static inline int wine_ko_wrmsr(int fd, __u32 msr, __u64 val)
{
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_WRMSR;
    m.u.msr.msr = msr;
    m.u.msr.value = val;
    return wine_ko_call(fd, &m, NULL, 0, NULL, 0);
}
static inline int wine_ko_in_port(int fd, __u16 port, __u8 size, __u32 *out)
{
    struct wine_ko_msg m;
    int rc;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_IN_PORT;
    m.u.port.port = port;
    m.u.port.size = size;
    rc = wine_ko_call(fd, &m, NULL, 0, NULL, 0);
    if (!rc) *out = m.u.port.value;
    return rc;
}
static inline int wine_ko_out_port(int fd, __u16 port, __u8 size, __u32 val)
{
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_OUT_PORT;
    m.u.port.port = port;
    m.u.port.size = size;
    m.u.port.value = val;
    return wine_ko_call(fd, &m, NULL, 0, NULL, 0);
}

/* ---- 物理页 / DMA ---- */
static inline int wine_ko_alloc_pages(int fd, __u32 order, __u64 *gpa_out, __u64 *count_out)
{
    struct wine_ko_msg m;
    int rc;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_ALLOC_PAGES;
    m.u.page.order = order;
    rc = wine_ko_call(fd, &m, NULL, 0, NULL, 0);
    if (!rc) {
        *gpa_out = m.u.page.gpa;
        if (count_out) *count_out = m.u.page.count;
    }
    return rc;
}
static inline int wine_ko_free_pages(int fd, __u64 gpa, __u64 count)
{
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_FREE_PAGES;
    m.u.page.gpa = gpa;
    m.u.page.count = count;
    return wine_ko_call(fd, &m, NULL, 0, NULL, 0);
}
static inline int wine_ko_io_map(int fd, __u64 phys, __u64 size,
                                  __u64 *gpa_out, __u64 *hva_out)
{
    struct wine_ko_msg m;
    int rc;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_IO_MAP;
    m.u.map.phys = phys;
    m.u.map.size = size;
    rc = wine_ko_call(fd, &m, NULL, 0, NULL, 0);
    if (!rc) {
        *gpa_out = m.u.map.gpa;
        *hva_out = m.u.map.hva;
    }
    return rc;
}
static inline int wine_ko_map_to_user(int fd, __u64 gpa, __u64 pages)
{
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_MAP_TO_USER;
    m.u.page.gpa = gpa;
    m.u.page.count = pages;
    return wine_ko_call(fd, &m, NULL, 0, NULL, 0);
}
/* mmap 已注册的 gpa 到用户态 */
static inline void *wine_ko_mmap_gpa(int fd, __u64 gpa, __u64 size)
{
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
                   (off_t)gpa);
    if (p == MAP_FAILED)
        return NULL;
    return p;
}

/* ---- PCI ---- */
static inline int wine_ko_pci_read_cfg(int fd, __u32 bus, __u32 dev, __u32 fn,
                                        __u32 off, __u32 len, __u64 *config)
{
    struct wine_ko_msg m;
    int rc;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_PCI_READ_CFG;
    m.u.pci.bus = bus;
    m.u.pci.dev = dev;
    m.u.pci.fn = fn;
    m.u.pci.off = off;
    m.u.pci.len = len;
    rc = wine_ko_call(fd, &m, NULL, 0, NULL, 0);
    if (!rc) *config = m.u.pci.config;
    return rc;
}

/* ---- 中断 ---- */
struct wine_ko_irq_req {
    __u32 irq;
    __s32 eventfd_fd;
    __u32 vector;
} __attribute__((packed));
static inline int wine_ko_request_irq(int fd, __u32 irq, int eventfd_fd,
                                       __u32 vector, __u64 *cookie)
{
    struct wine_ko_msg m;
    struct wine_ko_irq_req req;
    int rc;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_REQUEST_IRQ;
    req.irq = irq;
    req.eventfd_fd = eventfd_fd;
    req.vector = vector;
    rc = wine_ko_call(fd, &m, &req, sizeof(req), NULL, 0);
    if (!rc) *cookie = m.u.irq.cookie;
    return rc;
}
static inline int wine_ko_free_irq(int fd, __u64 cookie)
{
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_FREE_IRQ;
    m.u.irq.cookie = cookie;
    return wine_ko_call(fd, &m, NULL, 0, NULL, 0);
}


/* ============ KO 可用性状态机 + Ring3 降级 ============ */

enum wine_ko_state {
    WINE_KO_UNKNOWN    = 0,
    WINE_KO_ACTIVE     = 1,   /* /dev/wine_ko 打开成功: 完整模式 */
    WINE_KO_RING3_ONLY = 2,   /* open 失败: 纯用户态降级模式 */
};

/* 探测 KO 可用性, 设置全局状态. 进程启动时调一次.
 * 返回 WINE_KO_ACTIVE 或 WINE_KO_RING3_ONLY (永不失败). */
static inline enum wine_ko_state wine_ko_probe(void)
{
    static enum wine_ko_state cached = WINE_KO_UNKNOWN;
    if (cached != WINE_KO_UNKNOWN)
        return cached;

    int fd = open(WINE_KO_DEV_PATH, O_RDWR);
    if (fd >= 0) {
        /* 尝试一次真调用确认设备可用 */
        struct wine_ko_msg m;
        memset(&m, 0, sizeof(m));
        m.cmd = WINE_KO_CMD_READ_TSC;
        if (ioctl(fd, WINE_KO_IOCTL_CMD, &m) == 0) {
            close(fd);
            cached = WINE_KO_ACTIVE;
            return cached;
        }
        close(fd);
    }
    cached = WINE_KO_RING3_ONLY;
    return cached;
}

/* 查询当前模式 */
static inline int wine_ko_is_active(void)  { return wine_ko_probe() == WINE_KO_ACTIVE; }
static inline int wine_ko_is_ring3_only(void) { return wine_ko_probe() == WINE_KO_RING3_ONLY; }

/* 打开 KO (仅 ACTIVE 模式有效). RING3_ONLY 时返回 -ENOENT */
static inline int wine_ko_open_ex(int *ring3_only)
{
    *ring3_only = 0;
    if (wine_ko_probe() != WINE_KO_ACTIVE) {
        *ring3_only = 1;
        return -ENOENT;
    }
    return wine_ko_open();
}

#endif /* WINE_KO_CLIENT_H */