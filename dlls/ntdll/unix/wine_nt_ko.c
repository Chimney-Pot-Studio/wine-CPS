/* wine_nt_ko.c - KO (wine_ko_backend.ko) 用户态客户端接入
 *
 * 给 NT API 的 Mm、端口、MSR 实现提供"真特权"后端.
 * KO 不可用时优雅降级 (返回 STATUS_NOT_IMPLEMENTED, 让驱动自己处理).
 *
 * 设计:
 *   - 单例 fd (进程级, 线程安全用 pthread_mutex)
 *   - 每个 MMIO 映射记录 (gpa, hva, size, user_va) 表, 便于释放
 *   - 首次使用时才 open, 避免 ntdll 启动开销
 */
/* KO ioctl 协议用 __u32 等 (linux/uapi) */
#include <linux/types.h>
#include <linux/ioctl.h>

#include <stdint.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/mman.h>

#include "wine_nt_runtime.h"

/* KO 协议 (与内核侧 include/ioctl_proto.h 完全一致) */
#define WINE_KO_DEV_PATH "/dev/wine_ko"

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

#define WINE_KO_CMD_RDMSR             0x100
#define WINE_KO_CMD_WRMSR             0x101
#define WINE_KO_CMD_CPUID             0x102
#define WINE_KO_CMD_READ_CR           0x103
#define WINE_KO_CMD_WRITE_CR          0x104
#define WINE_KO_CMD_SIDT              0x105
#define WINE_KO_CMD_SGDT              0x106
#define WINE_KO_CMD_READ_TSC          0x109
#define WINE_KO_CMD_IN_PORT           0x200
#define WINE_KO_CMD_OUT_PORT          0x201
#define WINE_KO_CMD_IO_MAP            0x300
#define WINE_KO_CMD_IO_UNMAP          0x301
#define WINE_KO_CMD_ALLOC_PAGES       0x310
#define WINE_KO_CMD_FREE_PAGES        0x311
#define WINE_KO_CMD_ALLOC_CONTIG      0x320
#define WINE_KO_CMD_FREE_CONTIG       0x321
#define WINE_KO_CMD_DMA_ALLOC_COH     0x330
#define WINE_KO_CMD_DMA_FREE_COH      0x331
#define WINE_KO_CMD_MAP_TO_USER       0x340
#define WINE_KO_CMD_GVA_TO_GPA        0x350
#define WINE_KO_CMD_GET_PHYS_RANGES  0x360
#define WINE_KO_CMD_PCI_READ_CFG      0x400
#define WINE_KO_CMD_PCI_WRITE_CFG     0x401
#define WINE_KO_CMD_REQUEST_IRQ       0x500
#define WINE_KO_CMD_FREE_IRQ          0x501
#define WINE_KO_CMD_IRQ_ACK          0x502
#define WINE_KO_CMD_GET_PENDING_IRQ   0x504

#define WINE_KO_MAGIC 'K'
#define WINE_KO_IOCTL_CMD  _IOWR(WINE_KO_MAGIC, 0x01, struct wine_ko_msg)

#define WIN_STATUS_SUCCESS             0x00000000
#define WIN_STATUS_NOT_IMPLEMENTED     0xC0000002
#define WIN_STATUS_NO_MEMORY           0xC0000017

/* ============ 单例 fd + 状态 ============ */
static int ko_fd = -1;
static int ko_probed;
static int ko_available;
static pthread_mutex_t ko_lock = PTHREAD_MUTEX_INITIALIZER;

/* 探测 KO (只做一次) */
int wine_nt_ko_probe(void)
{
    if (ko_probed) return ko_available;
    ko_probed = 1;

    int fd = open(WINE_KO_DEV_PATH, O_RDWR);
    if (fd < 0) {
        ko_available = 0;
        return 0;
    }
    /* sanity: READ_TSC 应返回 0 */
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_READ_TSC;
    m.magic = WINE_KO_MSG_MAGIC;
    if (ioctl(fd, WINE_KO_IOCTL_CMD, &m) != 0) {
        close(fd);
        ko_available = 0;
        return 0;
    }
    close(fd);
    ko_available = 1;
    return 1;
}

static int ko_get_fd(void);

/* 公开 fd 访问器 (供 wine_nt_irq.c 直接 ioctl) */
int wine_nt_ko_get_fd(void)
{
    return ko_get_fd();
}

static int ko_get_fd(void)
{
    if (!wine_nt_ko_probe()) return -1;
    if (ko_fd >= 0) return ko_fd;

    pthread_mutex_lock(&ko_lock);
    if (ko_fd < 0)
        ko_fd = open(WINE_KO_DEV_PATH, O_RDWR);
    pthread_mutex_unlock(&ko_lock);
    return ko_fd;
}

/* 通用 ioctl */
static int ko_call(struct wine_ko_msg *m)
{
    int fd = ko_get_fd();
    if (fd < 0) return -ENODEV;
    m->magic = WINE_KO_MSG_MAGIC;
    m->in_size = 0;
    m->out_size = 0;
    int rc = ioctl(fd, WINE_KO_IOCTL_CMD, m);
    if (rc < 0) return -errno;
    if (m->status != WIN_STATUS_SUCCESS) return -EINVAL;
    return 0;
}

/* ============ NT API 后端实现 (供 ntapi_impl.c 调用) ============ */

/* MmMapIoSpace: KO 的 IO_MAP + MAP_TO_USER + mmap */
NTSTATUS wine_nt_ko_map_io(uint64_t phys, size_t len, void **out_va)
{
    if (!wine_nt_ko_probe()) return WIN_STATUS_NOT_IMPLEMENTED;
    if (len == 0 || (len & 0xFFF)) return WIN_STATUS_NOT_IMPLEMENTED;

    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_IO_MAP;
    m.u.map.phys = phys;
    m.u.map.size = len;
    if (ko_call(&m) != 0)
        return WIN_STATUS_NOT_IMPLEMENTED;

    /* 注册给用户态 mmap */
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_MAP_TO_USER;
    m.u.page.gpa = m.u.map.gpa;
    m.u.page.count = (len + 0xFFF) >> 12;
    if (ko_call(&m) != 0)
        return WIN_STATUS_NOT_IMPLEMENTED;

    void *va = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, ko_fd,
                    (off_t)m.u.page.gpa);
    if (va == MAP_FAILED)
        return WIN_STATUS_NO_MEMORY;
    *out_va = va;
    return WIN_STATUS_SUCCESS;
}

void wine_nt_ko_unmap_io(void *va, size_t len)
{
    if (va) munmap(va, (len + 0xFFF) & ~0xFFFUL);
}

uint64_t wine_nt_ko_gpa_of(void *va)
{
    if (!wine_nt_ko_probe()) return 0;
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_GVA_TO_GPA;
    m.u.translate.gva = (uint64_t)(uintptr_t)va;
    if (ko_call(&m) != 0) return 0;
    return m.u.translate.gpa;
}

int wine_nt_ko_read_port(uint16_t port, uint8_t size, uint32_t *out)
{
    if (!wine_nt_ko_probe()) return -ENODEV;
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_IN_PORT;
    m.u.port.port = port;
    m.u.port.size = size;
    if (ko_call(&m) != 0) return -EIO;
    *out = m.u.port.value;
    return 0;
}

int wine_nt_ko_write_port(uint16_t port, uint8_t size, uint32_t val)
{
    if (!wine_nt_ko_probe()) return -ENODEV;
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_OUT_PORT;
    m.u.port.port = port;
    m.u.port.size = size;
    m.u.port.value = val;
    return ko_call(&m);
}

int wine_nt_ko_rdmsr(uint32_t msr, uint64_t *out)
{
    if (!wine_nt_ko_probe()) return -ENODEV;
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_RDMSR;
    m.u.msr.msr = msr;
    if (ko_call(&m) != 0) return -EIO;
    *out = m.u.msr.value;
    return 0;
}

int wine_nt_ko_wrmsr(uint32_t msr, uint64_t val)
{
    if (!wine_nt_ko_probe()) return -ENODEV;
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_WRMSR;
    m.u.msr.msr = msr;
    m.u.msr.value = val;
    return ko_call(&m);
}

int wine_nt_ko_pci_read_cfg(uint32_t bus, uint32_t dev, uint32_t fn,
                             uint32_t off, uint32_t len, uint64_t *out)
{
    if (!wine_nt_ko_probe()) return -ENODEV;
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_PCI_READ_CFG;
    m.u.pci.bus = bus;
    m.u.pci.dev = dev;
    m.u.pci.fn = fn;
    m.u.pci.off = off;
    m.u.pci.len = len;
    if (ko_call(&m) != 0) return -EIO;
    *out = m.u.pci.config;
    return 0;
}

int wine_nt_ko_alloc_pages(uint32_t order, uint64_t *gpa, uint64_t *count)
{
    if (!wine_nt_ko_probe()) return -ENODEV;
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_ALLOC_PAGES;
    m.u.page.order = order;
    if (ko_call(&m) != 0) return -ENOMEM;
    *gpa = m.u.page.gpa;
    if (count) *count = m.u.page.count;
    return 0;
}

int wine_nt_ko_free_pages(uint64_t gpa, uint64_t count)
{
    if (!wine_nt_ko_probe()) return -ENODEV;
    struct wine_ko_msg m;
    memset(&m, 0, sizeof(m));
    m.cmd = WINE_KO_CMD_FREE_PAGES;
    m.u.page.gpa = gpa;
    m.u.page.count = count;
    return ko_call(&m);
}