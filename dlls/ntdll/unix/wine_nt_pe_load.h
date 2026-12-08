/* pe_load.h - 用户态 PE 加载器 (内核驱动运行时)
 *
 * 目标: 在 Wine 进程内加载 .sys PE 镜像:
 *   1. 解析 DOS/NT 头, 读节区
 *   2. 按 SectionAlignment 映射节区到内存 (虚拟布局)
 *   3. 应用基址重定位 (RELOCS)
 *   4. 解析导入表
 *   5. 返回入口点 (DriverEntry) 地址
 *
 * 简化取舍:
 *   - 只支持 PE32+ (x64)
 *   - 不处理 SEH/异常表/ACL/完整性检查 (无安全需求)
 */
#ifndef WINE_NT_PE_LOAD_H
#define WINE_NT_PE_LOAD_H

#include <stdint.h>
#include <stddef.h>

/* WORD/DWORD 等基础类型: 独立编译时自带, Wine 编译时来自 windef.h */
#ifdef __WINESRC__
#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winnt.h"
#else
typedef uint32_t DWORD;
typedef uint64_t ULONGLONG;
typedef uint16_t WORD;
typedef uint8_t  BYTE;

#define IMAGE_DOS_SIGNATURE 0x5A4D      /* MZ */
#define IMAGE_NT_SIGNATURE  0x00004550  /* PE00 */
#define IMAGE_FILE_MACHINE_AMD64 0x8664

#define IMAGE_SCN_CNT_CODE               0x00000020
#define IMAGE_SCN_CNT_INITIALIZED_DATA   0x00000040
#define IMAGE_SCN_CNT_UNINITIALIZED_DATA 0x00000080
#define IMAGE_SCN_MEM_DISCARDABLE        0x02000000
#define IMAGE_SCN_MEM_EXECUTE            0x20000000
#define IMAGE_SCN_MEM_READ               0x40000000
#define IMAGE_SCN_MEM_WRITE              0x80000000

#define IMAGE_DIRECTORY_ENTRY_EXPORT     0
#define IMAGE_DIRECTORY_ENTRY_IMPORT     1
#define IMAGE_DIRECTORY_ENTRY_BASERELOC  5
#define IMAGE_DIRECTORY_ENTRY_DEBUG      6

#define IMAGE_REL_BASED_ABSOLUTE         0
#define IMAGE_REL_BASED_HIGH             1
#define IMAGE_REL_BASED_LOW              2
#define IMAGE_REL_BASED_HIGHLOW          3
#define IMAGE_REL_BASED_DIR64           10
#endif  /* __WINESRC__ / standalone */

typedef struct {
    WORD e_magic;
    WORD e_cblp, e_cp, e_crlc, e_cparhdr, e_minalloc, e_maxalloc;
    WORD e_ss, e_sp, e_csum, e_ip, e_cs, e_lfarlc, e_ovno;
    WORD e_res[4];
    WORD e_oemid, e_oeminfo;
    WORD e_res2[10];
    DWORD e_lfanew;
} WNT_IMAGE_DOS_HEADER;

typedef struct {
    WORD Machine;
    WORD NumberOfSections;
    DWORD TimeDateStamp;
    DWORD PointerToSymbolTable;
    DWORD NumberOfSymbols;
    WORD SizeOfOptionalHeader;
    WORD Characteristics;
} WNT_IMAGE_FILE_HEADER;

typedef struct {
    DWORD VirtualAddress;
    DWORD Size;
} WNT_IMAGE_DATA_DIRECTORY;

typedef struct {
    WORD Magic;
    BYTE MajorLinkerVersion, MinorLinkerVersion;
    DWORD SizeOfCode, SizeOfInitializedData, SizeOfUninitializedData;
    DWORD AddressOfEntryPoint;
    DWORD BaseOfCode;            /* PE32+: 无 BaseOfData */
    ULONGLONG ImageBase;
    DWORD SectionAlignment;
    DWORD FileAlignment;
    WORD MajorOperatingSystemVersion, MinorOperatingSystemVersion;
    WORD MajorImageVersion, MinorImageVersion;
    WORD MajorSubsystemVersion, MinorSubsystemVersion;
    DWORD Win32VersionValue;
    DWORD SizeOfImage, SizeOfHeaders;
    DWORD CheckSum;
    WORD Subsystem;
    WORD DllCharacteristics;
    ULONGLONG SizeOfStackReserve, SizeOfStackCommit;
    ULONGLONG SizeOfHeapReserve, SizeOfHeapCommit;
    DWORD LoaderFlags, NumberOfRvaAndSizes;
    WNT_IMAGE_DATA_DIRECTORY DataDirectory[16];
} WNT_IMAGE_OPTIONAL_HEADER64;

typedef struct {
    DWORD Signature;
    WNT_IMAGE_FILE_HEADER FileHeader;
    WNT_IMAGE_OPTIONAL_HEADER64 OptionalHeader;
} WNT_IMAGE_NT_HEADERS64;

typedef struct {
    BYTE Name[8];
    DWORD VirtualSize;
    DWORD VirtualAddress;
    DWORD SizeOfRawData;
    DWORD PointerToRawData;
    DWORD PointerToRelocations, PointerToLinenumbers;
    WORD NumberOfRelocations, NumberOfLinenumbers;
    DWORD Characteristics;
} WNT_IMAGE_SECTION_HEADER;

typedef struct {
    DWORD OriginalFirstThunk;      /* ILT (hint-name array) */
    DWORD TimeDateStamp;
    DWORD ForwarderChain;
    DWORD Name;                    /* RVA to DLL name string */
    DWORD FirstThunk;              /* IAT */
} WNT_IMAGE_IMPORT_DESCRIPTOR;

typedef struct {
    DWORD Characteristics;
    DWORD TimeDateStamp;
    DWORD ForwarderChain;
    DWORD Name;
    DWORD Base;
    DWORD NumberOfFunctions;
    DWORD NumberOfNames;
    DWORD AddressOfFunctions;
    DWORD AddressOfNames;
    DWORD AddressOfNameOrdinals;
} WNT_IMAGE_EXPORT_DIRECTORY;

typedef struct {
    DWORD VirtualAddress;
    DWORD SizeOfBlock;
} WNT_IMAGE_BASE_RELOCATION;

typedef struct {
    WORD Hint;
    BYTE Name[1];              /* NUL-terminated ASCII */
} WNT_IMAGE_IMPORT_BY_NAME;

/* 单个导入函数解析结果 */
typedef struct pe_import_func {
    char    *name;             /* 函数名 (strdup) 或 NULL if by ordinal */
    uint64_t ordinal;
    void   **iat_slot;         /* 指向镜像内 IAT 槽位 */
} PE_IMPORT_FUNC;

/* 一个 DLL 的导入 */
typedef struct {
    char    *dll_name;
    PE_IMPORT_FUNC *funcs;
    int count;
} PE_IMPORT;

typedef struct {
    char     *file_data;
    size_t    file_size;
    void     *image_base;      /* 按 SectionAlignment 布局的镜像 */
    size_t    image_size;
    void     *entry_point;     /* DriverEntry */
    WNT_IMAGE_NT_HEADERS64 *nt;
    WNT_IMAGE_EXPORT_DIRECTORY *exports;
    char     *dll_name;

    PE_IMPORT *imports;
    int imports_count;
} PE_IMAGE;

/* ---- API ---- */
PE_IMAGE *pe_load_file(const char *path);
int       pe_load_mem(const void *data, size_t size, PE_IMAGE *out);
void      pe_free(PE_IMAGE *img);

int       pe_apply_relocations(PE_IMAGE *img);
void     *pe_get_export(PE_IMAGE *img, const char *name);

void     *pe_rva(PE_IMAGE *img, uint64_t rva);
int       pe_is_rva_mapped(PE_IMAGE *img, uint64_t rva);

#endif /* PE_LOAD_H */