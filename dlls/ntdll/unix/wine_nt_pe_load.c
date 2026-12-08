/* pe_load.c - PE 加载器实现 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#include "wine_nt_pe_load.h"
#include "wine_nt_log.h"

#define DBG(...) do { if (getenv("PE_DEBUG")) WNT_LOG2(__VA_ARGS__); } while (0)

/* 读整个文件 */
static char *read_all(const char *path, size_t *out_size)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) < 0) { close(fd); return NULL; }
    size_t sz = st.st_size;
    char *buf = malloc(sz);
    if (!buf) { close(fd); return NULL; }
    size_t got = 0;
    while (got < sz) {
        ssize_t r = read(fd, buf + got, sz - got);
        if (r <= 0) break;
        got += r;
    }
    close(fd);
    if (got != sz) { free(buf); return NULL; }
    *out_size = sz;
    return buf;
}

static const char *ntosstr(uint16_t m)
{
    switch (m) {
    case 0x014c: return "i386";
    case 0x8664: return "AMD64";
    case 0x01c4: return "ARMNT";
    case 0xaa64: return "ARM64";
    default: return "unknown";
    }
}

int pe_load_mem(const void *data, size_t size, PE_IMAGE *out)
{
    if (size < sizeof(WNT_IMAGE_DOS_HEADER)) return -1;
    memset(out, 0, sizeof(*out));

    char *file = malloc(size);
    if (!file) return -1;
    memcpy(file, data, size);
    out->file_data = file;
    out->file_size = size;

    WNT_IMAGE_DOS_HEADER *dos = (WNT_IMAGE_DOS_HEADER *)file;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        DBG("bad DOS signature\n");
        goto fail;
    }
    if ((size_t)dos->e_lfanew + sizeof(WNT_IMAGE_NT_HEADERS64) > size)
        goto fail;

    WNT_IMAGE_NT_HEADERS64 *nt = (WNT_IMAGE_NT_HEADERS64 *)(file + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        DBG("bad NT signature\n");
        goto fail;
    }
    if (nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) {
        DBG("unsupported machine %s (only AMD64)\n", ntosstr(nt->FileHeader.Machine));
        goto fail;
    }
    if (nt->OptionalHeader.Magic != 0x020b) {   /* PE32+ */
        DBG("not PE32+ (magic=0x%x)\n", nt->OptionalHeader.Magic);
        goto fail;
    }
    out->nt = nt;
    out->image_size = nt->OptionalHeader.SizeOfImage;

    /* 分配 SectionAlignment 对齐的镜像 */
    size_t img_sz = (out->image_size + 0xFFF) & ~0xFFFUL;
    char *img = mmap(NULL, img_sz, PROT_READ|PROT_WRITE,
                     MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    if (img == MAP_FAILED) goto fail;
    out->image_base = img;

    /* 1. 拷贝 headers */
    size_t hdrsz = nt->OptionalHeader.SizeOfHeaders;
    if (hdrsz > size) hdrsz = size;
    memcpy(img, file, hdrsz);

    /* 2. 拷贝各节区 (虚拟 layout) */
    WNT_IMAGE_SECTION_HEADER *sec = (WNT_IMAGE_SECTION_HEADER*)((char*)&nt->OptionalHeader
        + nt->FileHeader.SizeOfOptionalHeader);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (sec[i].SizeOfRawData == 0) {
            DBG("  section %-8s rva=0x%x rawsize=0 (skip)\n", sec[i].Name, sec[i].VirtualAddress);
            continue;
        }
        if (sec[i].PointerToRawData + sec[i].SizeOfRawData > size) {
            DBG("  section %-8s raw out of file!\n", sec[i].Name);
            goto fail;
        }
        memcpy(img + sec[i].VirtualAddress,
               file + sec[i].PointerToRawData,
               sec[i].SizeOfRawData);
        DBG("  section %-8s rva=0x%-8x vsize=0x%-8x raw=0x%x\n",
            sec[i].Name, sec[i].VirtualAddress, sec[i].VirtualSize, sec[i].SizeOfRawData);
    }

    /* 3. 重定位 (按实际 mmap 地址应用) */
    if (pe_apply_relocations(out) != 0) {
        DBG("relocation failed\n");
        goto fail;
    }

    /* 4. 导出表 (可选) */
    out->exports = pe_rva(out, nt->OptionalHeader.DataDirectory[0].VirtualAddress);
    out->entry_point = pe_rva(out, nt->OptionalHeader.AddressOfEntryPoint);

    /* 5. DLL 名称: 从文件名或导出表取 */
    {
        /* 用导出表 name 或 "driver.sys" */
        (void)0;
        if (out->exports && out->exports->Name) {
            const char *n = pe_rva(out, out->exports->Name);
            if (n) out->dll_name = strdup(n);
        }
        if (!out->dll_name) out->dll_name = strdup("driver.sys");
    }

    /* 6. 导入表解析 */
    DWORD imp_rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (imp_rva) {
        WNT_IMAGE_IMPORT_DESCRIPTOR *imp = pe_rva(out, imp_rva);
        if (imp) {
            int n = 0;
            while (imp[n].Name) n++;
            out->imports_count = n;
            out->imports = calloc(n, sizeof(PE_IMPORT));
            for (int i = 0; i < n; i++) {
                char *dllname = pe_rva(out, imp[i].Name);
                out->imports[i].dll_name = dllname ? strdup(dllname) : strdup("?");
                /* 数函数个数 */
                DWORD ilt_rva = imp[i].OriginalFirstThunk ? imp[i].OriginalFirstThunk
                                                          : imp[i].FirstThunk;
                void *ilt = pe_rva(out, ilt_rva);
                void **iat = pe_rva(out, imp[i].FirstThunk);
                if (!ilt || !iat) continue;
                int fc = 0;
                while (((uint64_t *)ilt)[fc]) fc++;
                out->imports[i].count = fc;
                out->imports[i].funcs = calloc(fc, sizeof(PE_IMPORT_FUNC));
                for (int j = 0; j < fc; j++) {
                    uint64_t v = ((uint64_t *)ilt)[j];
                    out->imports[i].funcs[j].iat_slot = &iat[j];
                    if (v & (1ULL << 63)) {
                        /* by ordinal */
                        out->imports[i].funcs[j].ordinal = v & 0xFFFF;
                    } else {
                        WNT_IMAGE_IMPORT_BY_NAME *h = pe_rva(out, v);
                        if (h) out->imports[i].funcs[j].name = strdup((char *)h->Name);
                    }
                }
                DBG("  import DLL %s: %d funcs\n", out->imports[i].dll_name, fc);
            }
        }
    }

    return 0;

fail:
    pe_free(out);
    return -1;
}

int pe_apply_relocations(PE_IMAGE *img)
{
    WNT_IMAGE_NT_HEADERS64 *nt = img->nt;
    DWORD reloc_rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC].VirtualAddress;
    if (!reloc_rva) return 0;

    WNT_IMAGE_BASE_RELOCATION *r = pe_rva(img, reloc_rva);
    if (!r) return -1;
    char *end = (char *)r + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC].Size;

    uint64_t old_base = nt->OptionalHeader.ImageBase;
    uint64_t new_base = (uint64_t)img->image_base;
    int64_t delta = (int64_t)(new_base - old_base);

    DBG("relocating: old_base=0x%llx new=0x%llx delta=0x%llx\n",
            (unsigned long long)old_base, (unsigned long long)new_base, (unsigned long long)delta);
    if (delta == 0) return 0;

    while ((char *)r < end && r->VirtualAddress) {
        DWORD count = (r->SizeOfBlock - sizeof(*r)) / sizeof(WORD);
        WORD *entries = (WORD *)(r + 1);
        for (DWORD i = 0; i < count; i++) {
            WORD type = entries[i] >> 12;
            WORD off = entries[i] & 0xFFF;
            void *target = (char *)img->image_base + r->VirtualAddress + off;
            switch (type) {
            case IMAGE_REL_BASED_ABSOLUTE: break;
            case IMAGE_REL_BASED_HIGH:     *(WORD *)target += (WORD)delta; break;
            case IMAGE_REL_BASED_LOW:       *(WORD *)target += (WORD)delta; break;
            case IMAGE_REL_BASED_HIGHLOW:  *(DWORD *)target += (DWORD)delta; break;
            case IMAGE_REL_BASED_DIR64:    *(uint64_t *)target += (uint64_t)delta; break;
            default:
                DBG("unknown reloc type %u\n", type);
                break;
            }
        }
        r = (WNT_IMAGE_BASE_RELOCATION *)((char *)r + r->SizeOfBlock);
    }
    return 0;
}

void *pe_get_export(PE_IMAGE *img, const char *name)
{
    if (!img->exports) { DBG("exports NULL\n"); return NULL; }
    WNT_IMAGE_EXPORT_DIRECTORY *e = img->exports;
    DWORD *names = pe_rva(img, e->AddressOfNames);
    WORD  *ords  = pe_rva(img, e->AddressOfNameOrdinals);   /* ordinals are WORDs */
    DWORD *funcs = pe_rva(img, e->AddressOfFunctions);
    if (!names || !ords || !funcs) {
        DBG("export tables not in image: names=%p ords=%p funcs=%p\n",
            (void*)names, (void*)ords, (void*)funcs);
        return NULL;
    }
    if (e->NumberOfNames > 4096) { DBG("bad NumberOfNames %u\n", e->NumberOfNames); return NULL; }

    for (DWORD i = 0; i < e->NumberOfNames; i++) {
        char *n = pe_rva(img, names[i]);
        if (n && strcmp(n, name) == 0)
            return pe_rva(img, funcs[ords[i]]);   /* ords[i] is WORD index */
    }
    return NULL;
}

void *pe_rva(PE_IMAGE *img, uint64_t rva)
{
    if (!rva || !img->image_base) return NULL;
    if (rva >= img->image_size) return NULL;
    return (char *)img->image_base + rva;
}

int pe_is_rva_mapped(PE_IMAGE *img, uint64_t rva)
{
    return rva && rva < img->image_size;
}

PE_IMAGE *pe_load_file(const char *path)
{
    size_t sz;
    PE_IMAGE *img = calloc(1, sizeof(PE_IMAGE));
    if (!img) return NULL;

    /* pe_load_mem 内部会 copy file_data, 失败时它自己 free 那副本. */
    char *buf = read_all(path, &sz);
    if (!buf) { free(img); return NULL; }
    if (pe_load_mem(buf, sz, img) != 0) {
        free(buf);
        free(img);
        return NULL;
    }
    return img;
}

void pe_free(PE_IMAGE *img)
{
    if (!img) return;
    if (img->imports) {
        for (int i = 0; i < img->imports_count; i++) {
            free(img->imports[i].dll_name);
            for (int j = 0; j < img->imports[i].count; j++)
                free(img->imports[i].funcs[j].name);
            free(img->imports[i].funcs);
        }
        free(img->imports);
    }
    free(img->dll_name);
    if (img->image_base)
        munmap(img->image_base, (img->image_size + 0xFFF) & ~0xFFFUL);
    free(img->file_data);
    memset(img, 0, sizeof(*img));
}
