/* wine_nt_ko.h - KO 客户端接口 (ntapi 层用) */
#ifndef WINE_NT_KO_H
#define WINE_NT_KO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* NTSTATUS 风格返回值 (与 wine_nt_runtime.h 的 WNT_ 前缀不同,
 * 这里沿用 NT API 层的 STATUS_* 常量) */

/* 探测 KO 可用性 (0=不可用, 1=可用) */
int wine_nt_ko_probe(void);

/* MMIO */
int  wine_nt_ko_map_io(uint64_t phys, size_t len, void **out_va);
void wine_nt_ko_unmap_io(void *va, size_t len);
uint64_t wine_nt_ko_gpa_of(void *va);

/* I/O 端口 */
int wine_nt_ko_read_port(uint16_t port, uint8_t size, uint32_t *out);
int wine_nt_ko_write_port(uint16_t port, uint8_t size, uint32_t val);

/* MSR */
int wine_nt_ko_rdmsr(uint32_t msr, uint64_t *out);
int wine_nt_ko_wrmsr(uint32_t msr, uint64_t val);

/* PCI config space */
int wine_nt_ko_pci_read_cfg(uint32_t bus, uint32_t dev, uint32_t fn,
                             uint32_t off, uint32_t len, uint64_t *out);

/* 物理页 */
int wine_nt_ko_alloc_pages(uint32_t order, uint64_t *gpa, uint64_t *count);
int wine_nt_ko_free_pages(uint64_t gpa, uint64_t count);

#ifdef __cplusplus
}
#endif

#endif /* WINE_NT_KO_H */
