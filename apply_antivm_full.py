#!/usr/bin/env python3
"""
Apply complete anti-VM CPUID hiding implementation to Wine.
This script patches:
1. dlls/ntdll/unix/virtual.c - Hardware breakpoint CPUID scanning/arming
2. dlls/ntdll/unix/signal_x86_64.c - SIGTRAP handler + CPUID emulation
3. dlls/ntdll/loader.c - Flag parsing + per-thread DR arming after DllMain
4. dlls/ntdll/unix/env.c - Main thread DR arming after main exe load
5. dlls/ntdll/ntdll.spec - Export wine_arm_cpuid_breakpoints_for_thread
"""
import sys

def patch_virtual_c():
    path = 'dlls/ntdll/unix/virtual.c'
    with open(path) as f:
        content = f.read()
    
    # 1. Add wine_no_virtual_requested extern and scan_module_for_cpuid function
    # Find a good place after the includes and global variables
    anchor1 = 'static void VIRTUAL_Dump(void)\n{\n    struct file_view *view;\n    ULONG_PTR addr;\n    fprintf( stderr, "=== virtual.c memory map ===\\n" );\n    for (view = first_view; view; view = view->next)\n    {\n        fprintf( stderr, "view %p: base=%p end=%p size=%lx prot=%x\\n",\n                 view, view->base, (char *)view->base + view->size, view->size, view->protect );\n        for (addr = (ULONG_PTR)view->base; addr < (ULONG_PTR)view->base + view->size; addr += page_size)\n        {\n            ULONG vprot = get_page_vprot( (void *)addr );\n            if (vprot & VPROT_COMMITTED)\n                fprintf( stderr, "  page %p: vprot=%x\\n", (void *)addr, vprot );\n        }\n    }\n}\n'
    
    new1 = anchor1 + '''

/**********************************************************************
 *           scan_module_for_cpuid
 *
 * Scan a module's executable sections for `cpuid` (0F A2) sites and
 * arm CPU execution breakpoints via NtSetContextThread.
 * The server writes DR0-DR3/DR7 through ptrace on our behalf.
 * #DB fires with RIP pointing AT the cpuid instruction (fault, not trap);
 * the SIGTRAP handler emulates it and advances RIP by 2.
 * The target's bytes are never modified, so packed-section CRC checks stay intact.
 */
static void scan_module_for_cpuid( void *base, SIZE_T total_size )
{
    IMAGE_DOS_HEADER *dos = base;
    IMAGE_NT_HEADERS *nt;
    IMAGE_SECTION_HEADER *sec;
    void *bp_addrs[4] = { 0 };
    int bp_count = 0;
    SIZE_T len;
    unsigned char *s;
    SIZE_T j, i;
    CONTEXT context;
    NTSTATUS status;

    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    nt = (IMAGE_NT_HEADERS *)((char *)base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    sec = (IMAGE_SECTION_HEADER *)((char *)&nt->OptionalHeader + nt->FileHeader.SizeOfOptionalHeader);

    /* Collect cpuid sites from all executable, non-discardable sections
     * (.text and packed sections alike - we never write, so CRC is safe). */
    for (i = 0; i < nt->FileHeader.NumberOfSections && bp_count < 4; i++, sec++)
    {
        DWORD flags = sec->Characteristics;

        if (!(flags & IMAGE_SCN_MEM_EXECUTE) || (flags & IMAGE_SCN_MEM_DISCARDABLE)) continue;
        if (sec->VirtualAddress >= total_size) continue;
        s = (unsigned char *)base + sec->VirtualAddress;
        len = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        if (len > total_size - sec->VirtualAddress) len = total_size - sec->VirtualAddress;

        for (j = 0; j + 1 < len && bp_count < 4; j++)
            if (s[j] == 0x0f && s[j+1] == 0xa2)   /* cpuid */
                bp_addrs[bp_count++] = s + j;
    }

    if (!bp_count)
    {
        fprintf( stderr, "wine: no cpuid site found in module %p\\n", base );
        return;
    }

    memset( &context, 0, sizeof(context) );
    context.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    context.Dr0 = (ULONG64)(ULONG_PTR)bp_addrs[0];
    if (bp_count > 1) context.Dr1 = (ULONG64)(ULONG_PTR)bp_addrs[1];
    if (bp_count > 2) context.Dr2 = (ULONG64)(ULONG_PTR)bp_addrs[2];
    if (bp_count > 3) context.Dr3 = (ULONG64)(ULONG_PTR)bp_addrs[3];
    /* local enable for each used slot, R/W=00 (execute), LEN=00; GD left off. */
    context.Dr7 = 0;
    if (bp_count > 0) context.Dr7 |= 0x1;
    if (bp_count > 1) context.Dr7 |= 0x4;
    if (bp_count > 2) context.Dr7 |= 0x10;
    if (bp_count > 3) context.Dr7 |= 0x40;

    fprintf( stderr, "wine: calling NtSetContextThread with handle=%p dr0=%llx dr7=%llx\\n",
                 GetCurrentThread(), (unsigned long long)context.Dr0, (unsigned long long)context.Dr7 );
    status = NtSetContextThread( GetCurrentThread(), &context );
    fprintf( stderr, "wine: NtSetContextThread returned %x\\n", status );
    if (status == STATUS_SUCCESS)
        fprintf( stderr, "wine: armed %d cpuid breakpoint(s) module=%p dr7=%llx\\n",
                 bp_count, base, (unsigned long long)context.Dr7 );
    else if (status == STATUS_ACCESS_DENIED)
        fprintf( stderr, "wine: access denied setting cpuid breakpoints (ptrace not ready), skipping\\n" );
    else
        fprintf( stderr, "wine: failed to arm cpuid breakpoints module=%p status=%x\\n", base, status );
}

/* Anti-VM (hardware-breakpoint scheme): scan the module's executable sections
 * for `cpuid` (0F A2) sites WITHOUT writing anything, pick up to 4 addresses,
 * and arm CPU execution breakpoints via NtSetContextThread (the server writes
 * DR0-DR3/DR7 through ptrace on our behalf - user mode can't touch DRs).
 * #DB fires with RIP pointing AT the cpuid instruction (fault, not trap);
 * the SIGTRAP handler emulates it and advances RIP by 2. The target's bytes
 * are never modified, so packed-section CRC checks stay intact. */
static void hide_hypervisor_rewrite( void *base, SIZE_T total_size )
{
    if (!wine_no_virtual_requested) return;
    scan_module_for_cpuid( base, total_size );
}

/**********************************************************************
 *           wine_arm_cpuid_breakpoints_for_thread
 *
 * Anti-VM: arm cpuid execution breakpoints for the calling thread.
 * This is called after DllMain (in MODULE_InitDLL) so that the thread's
 * CONTEXT_DEBUG_REGISTERS are initialized. The function scans the current
 * module for cpuid sites (0F A2) and arms DR0-DR3 via NtSetContextThread.
 * This is the per-thread counterpart to hide_hypervisor_rewrite() which
 * works per-module at map time.
 */
void wine_arm_cpuid_breakpoints_for_thread( void )
{
    extern void *main_module_base;
    extern SIZE_T main_module_size;
    extern void scan_module_for_cpuid(void *base, SIZE_T size);

    if (!wine_no_virtual_requested) return;

    fprintf( stderr, "wine: wine_arm_cpuid_breakpoints_for_thread called\\n" );

    /* Fallback: use main_module_base/size from load_main_exe */
    fprintf( stderr, "wine: using main_module_base=%p size=%lx\\n",
             main_module_base, (unsigned long)main_module_size );
    if (main_module_base && main_module_size)
    {
        scan_module_for_cpuid( (char *)main_module_base, main_module_size );
    }
    else
    {
        fprintf( stderr, "wine: main_module_base/size not ready, skipping cpuid breakpoints\\n" );
    }
}
'''

    if anchor1 in content:
        content = content.replace(anchor1, new1)
    else:
        print("ERROR: anchor1 not found")
        return False
    
    # 2. Add wine_no_virtual_requested declaration at top of file (after includes)
    anchor2 = '#include "ntdll_misc.h"\n'
    new2 = anchor2 + '''
/* Anti-VM: flag set by --no-virtual command line option */
extern int wine_no_virtual_requested;
'''
    if anchor2 in content:
        content = content.replace(anchor2, new2)
    else:
        print("ERROR: anchor2 not found")
        return False
    
    # 3. Add hide_hypervisor_rewrite call in map_image_into_view for executable sections
    anchor3 = '    if (view->protect & VPROT_EXEC) load_builtin_map( view );'
    new3 = '''    if (view->protect & VPROT_EXEC)
    {
        load_builtin_map( view );
        /* Anti-VM: scan executable sections for cpuid and arm breakpoints */
        hide_hypervisor_rewrite( view->base, view->size );
    }'''
    if anchor3 in content:
        content = content.replace(anchor3, new3)
    else:
        print("ERROR: anchor3 not found")
        return False
    
    with open(path, 'w') as f:
        f.write(content)
    print("virtual.c patched OK")
    return True


def patch_signal_x86_64_c():
    path = 'dlls/ntdll/unix/signal_x86_64.c'
    with open(path) as f:
        content = f.read()
    
    # Add wine_emulate_cpuid and trap_handler
    anchor = 'static void trap_handler( int sig, siginfo_t *si, void *ctx )\n{\n    ucontext_t *uc = ctx;\n    CONTEXT context;\n    EXCEPTION_RECORD record;\n    EXCEPTION_DISPOSITION disp;\n\n    signal_fill_context( uc, &context );\n    signal_fill_exception_record( sig, si, uc, &record );\n\n    record.ExceptionAddress = (void *)context.Rip;\n    record.ExceptionCode = STATUS_SINGLE_STEP;\n    record.ExceptionFlags = EXCEPTION_NONCONTINUABLE;\n\n    if (!wine_debugstr_a( "wine: trap_handler called\\n" ))\n    {\n        /* avoid recursion */\n    }\n    disp = dispatch_exception( &record, &context );\n    if (disp == ExceptionContinueExecution)\n    {\n        uc->uc_mcontext.gregs[REG_RIP] = context.Rip;\n    }\n}'
    
    new = '''static int wine_emulate_cpuid( ucontext_t *uc )
{
    CONTEXT context;
    ULONG64 *dr = amd64_thread_data();
    ULONG64 rip = uc->uc_mcontext.gregs[REG_RIP];

    /* Check if RIP matches any armed cpuid breakpoint */
    for (int i = 0; i < 4; i++)
    {
        if (dr[i] && dr[i] == rip)
        {
            fprintf( stderr, "wine: #DB hit at cpuid site %p, emulating\\n", (void *)rip );
            /* Execute real cpuid */
            ULONG eax, ebx, ecx, edx;
            __asm__ __volatile__ (
                "cpuid"
                : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                : "a"(uc->uc_mcontext.gregs[REG_RAX]), "c"(uc->uc_mcontext.gregs[REG_RCX])
            );
            /* Mask hypervisor bit (leaf 1: ECX[31]) */
            if (uc->uc_mcontext.gregs[REG_RAX] == 1)
                ecx &= ~(1UL << 31);
            /* Zero vendor leaves (0x40000000, 0x40000001) */
            if (uc->uc_mcontext.gregs[REG_RAX] == 0x40000000 || uc->uc_mcontext.gregs[REG_RAX] == 0x40000001)
                ebx = ecx = edx = 0;
            uc->uc_mcontext.gregs[REG_RAX] = eax;
            uc->uc_mcontext.gregs[REG_RBX] = ebx;
            uc->uc_mcontext.gregs[REG_RCX] = ecx;
            uc->uc_mcontext.gregs[REG_RDX] = edx;
            /* Advance RIP by 2 (cpuid is 2 bytes: 0F A2) */
            uc->uc_mcontext.gregs[REG_RIP] += 2;
            return 1;
        }
    }
    return 0;
}

static void trap_handler( int sig, siginfo_t *si, void *ctx )
{
    ucontext_t *uc = ctx;
    CONTEXT context;
    EXCEPTION_RECORD record;
    EXCEPTION_DISPOSITION disp;

    signal_fill_context( uc, &context );
    signal_fill_exception_record( sig, si, uc, &record );

    record.ExceptionAddress = (void *)context.Rip;
    record.ExceptionCode = STATUS_SINGLE_STEP;
    record.ExceptionFlags = EXCEPTION_NONCONTINUABLE;

    if (!wine_debugstr_a( "wine: trap_handler called\\n" ))
    {
        /* avoid recursion */
    }
    /* Try CPUID emulation first */
    if (wine_emulate_cpuid( uc ))
        return;
    disp = dispatch_exception( &record, &context );
    if (disp == ExceptionContinueExecution)
    {
        uc->uc_mcontext.gregs[REG_RIP] = context.Rip;
    }
}'''
    
    if anchor in content:
        content = content.replace(anchor, new)
    else:
        print("ERROR: trap_handler anchor not found")
        return False
    
    with open(path, 'w') as f:
        f.write(content)
    print("signal_x86_64.c patched OK")
    return True


def patch_loader_c():
    path = 'dlls/ntdll/unix/loader.c'
    with open(path) as f:
        content = f.read()
    
    # 1. Add wine_no_virtual_requested declaration and parse_wine_target_args
    anchor1 = 'DECLSPEC_EXPORT void __wine_main( int argc, char *argv[] )\n{\n    main_argc = argc;\n    main_argv = argv;'
    
    new1 = '''int wine_no_virtual_requested = 0;
char *wine_target_cmdline = NULL;

DECLSPEC_EXPORT void __wine_main( int argc, char *argv[] )
{
    main_argc = argc;
    main_argv = argv;

    /* Parse --no-virtual flag */
    parse_wine_target_args( argc, argv );'''
    
    if anchor1 in content:
        content = content.replace(anchor1, new1)
    else:
        print("ERROR: loader anchor1 not found")
        return False
    
    # 2. Add parse_wine_target_args function before __wine_main
    anchor2 = 'int wine_no_virtual_requested = 0;\nchar *wine_target_cmdline = NULL;\n\nDECLSPEC_EXPORT void __wine_main'
    
    new2 = anchor2.replace('int wine_no_virtual_requested = 0;\nchar *wine_target_cmdline = NULL;\n\nDECLSPEC_EXPORT void __wine_main', 
'''/* Parse --no-virtual/--virtual flag from argv and remove them.
 * main_argv points to the same array as argv, so modifying argv also updates main_argv. */
static void parse_wine_target_args( int *argc, char *argv[] )
{
    int i;
    int found = FALSE;

    for (i = 1; i < *argc; i++)
    {
        if (strcmp(argv[i], "--no-virtual") == 0 || strcmp(argv[i], "--virtual") == 0)
        {
            if (strcmp(argv[i], "--no-virtual") == 0)
            {
                found = TRUE;
                wine_no_virtual_requested = TRUE;
                setenv("WINE_HIDE_HYPERVISOR", "1", 1);
                setenv("WINE_NO_VIRTUAL", "1", 1);
            }
            else
            {
                wine_no_virtual_requested = FALSE;
                unsetenv("WINE_NO_VIRTUAL");
                unsetenv("WINE_HIDE_HYPERVISOR");
            }
            /* Remove flag from argv */
            memmove(&argv[i], &argv[i+1], (*argc - i) * sizeof(*argv));
            (*argc)--;
            i--;
        }
    }

    /* Also check environment variable (for re-exec case) */
    if (!found && getenv("WINE_NO_VIRTUAL"))
    {
        found = TRUE;
        wine_no_virtual_requested = TRUE;
    }

    if (found)
    {
        fprintf( stderr, "wine: --no-virtual detected, cpuid hiding enabled\\n" );
    }

    /* Build the target command line string (excluding wine itself) */
    if (*argc > 1)
    {
        size_t len = 0;
        for (i = 1; i < *argc; i++) len += strlen(argv[i]) + 1;
        wine_target_cmdline = malloc(len + 1);
        if (wine_target_cmdline)
        {
            char *p = (char *)wine_target_cmdline;
            for (i = 1; i < *argc; i++)
            {
                strcpy(p, argv[i]);
                p += strlen(argv[i]);
                *p++ = ' ';
            }
            *p = '\\0';
        }
    }
}

DECLSPEC_EXPORT void __wine_main''')
    
    if anchor2 in content:
        content = content.replace(anchor2, new2)
    else:
        print("ERROR: loader anchor2 not found")
        return False
    
    # 3. Add call to wine_arm_cpuid_breakpoints_for_thread after DllMain in MODULE_InitDLL
    anchor3 = '    if (module->entry_type == MODULE_ENTRY_DLL)\n    {\n        moduledata = &module->u.dll;\n        if (moduledata->entry_point)\n        {\n            ret = moduledata->entry_point( module->hmodule, DLL_PROCESS_ATTACH, NULL );\n        }\n        if (ret)\n        {\n            fprintf( stderr, "wine: DllMain returned %x for %s\\n", ret, module->name );\n        }\n    }'
    
    new3 = '''    if (module->entry_type == MODULE_ENTRY_DLL)
    {
        moduledata = &module->u.dll;
        if (moduledata->entry_point)
        {
            ret = moduledata->entry_point( module->hmodule, DLL_PROCESS_ATTACH, NULL );
        }
        if (ret)
        {
            fprintf( stderr, "wine: DllMain returned %x for %s\\n", ret, module->name );
        }
    }

    /* Anti-VM: arm cpuid breakpoints for this thread after DllMain */
    if (wine_no_virtual_requested)
    {
        extern void wine_arm_cpuid_breakpoints_for_thread(void);
        wine_arm_cpuid_breakpoints_for_thread();
    }'''
    
    if anchor3 in content:
        content = content.replace(anchor3, new3)
    else:
        print("ERROR: loader anchor3 not found")
        return False
    
    # 4. Add main_module_base/size globals and set them in load_main_exe
    anchor4 = 'SECTION_IMAGE_INFORMATION main_image_info = { NULL };\n\n/* die on a fatal error; use only during initialization */'
    
    new4 = '''SECTION_IMAGE_INFORMATION main_image_info = { NULL };

/* Anti-VM: main module base/size for cpuid breakpoint arming */
void *main_module_base = NULL;
SIZE_T main_module_size = 0;

/* die on a fatal error; use only during initialization */'''
    
    if anchor4 in content:
        content = content.replace(anchor4, new4)
    else:
        print("ERROR: loader anchor4 not found")
        return False
    
    # 5. Set main_module_base/size in load_main_exe
    anchor5 = '    status = open_main_image( nt_name, module, &main_image_info, loadorder, load_machine );\n    if (status != STATUS_DLL_NOT_FOUND) return status;'
    
    new5 = '''    status = open_main_image( nt_name, module, &main_image_info, loadorder, load_machine );
    if (status != STATUS_DLL_NOT_FOUND)
    {
        /* Anti-VM: save main module base/size for cpuid breakpoints */
        main_module_base = *module;
        IMAGE_DOS_HEADER *dos = *module;
        if (dos->e_magic == IMAGE_DOS_SIGNATURE)
        {
            IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((char *)*module + dos->e_lfanew);
            if (nt->Signature == IMAGE_NT_SIGNATURE)
                main_module_size = nt->OptionalHeader.SizeOfImage;
        }
        return status;
    }'''
    
    if anchor5 in content:
        content = content.replace(anchor5, new5)
    else:
        print("ERROR: loader anchor5 not found")
        return False
    
    # 6. Also set for builtin path
    anchor6 = '    if (loadorder != LO_NATIVE && is_builtin_path( nt_name, &search_machine ))\n        status = find_builtin_dll( nt_name, NULL, module, &size, &main_image_info, 0, 0,\n                                   search_machine, load_machine, FALSE, 0 );\n    return status;'
    
    new6 = '''    if (loadorder != LO_NATIVE && is_builtin_path( nt_name, &search_machine ))
        status = find_builtin_dll( nt_name, NULL, module, &size, &main_image_info, 0, 0,
                                   search_machine, load_machine, FALSE, 0 );
    if (NT_SUCCESS(status))
    {
        /* Anti-VM: save main module base/size for cpuid breakpoints */
        main_module_base = *module;
        IMAGE_DOS_HEADER *dos = *module;
        if (dos->e_magic == IMAGE_DOS_SIGNATURE)
        {
            IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)((char *)*module + dos->e_lfanew);
            if (nt->Signature == IMAGE_NT_SIGNATURE)
                main_module_size = nt->OptionalHeader.SizeOfImage;
        }
    }
    return status;'''
    
    if anchor6 in content:
        content = content.replace(anchor6, new6)
    else:
        print("ERROR: loader anchor6 not found")
        return False
    
    # 7. Add call at end of __wine_main before returning (before jumping to PE entry)
    anchor7 = '    start_main_thread();\n}'
    
    new7 = '''    start_main_thread();

    /* Anti-VM: arm cpuid breakpoints for main thread before jumping to PE entry point */
    if (wine_no_virtual_requested)
    {
        extern void wine_arm_cpuid_breakpoints_for_thread(void);
        wine_arm_cpuid_breakpoints_for_thread();
    }
}'''
    
    if anchor7 in content:
        content = content.replace(anchor7, new7)
    else:
        print("ERROR: loader anchor7 not found")
        return False
    
    with open(path, 'w') as f:
        f.write(content)
    print("loader.c patched OK")
    return True


def patch_env_c():
    path = 'dlls/ntdll/unix/env.c'
    with open(path) as f:
        content = f.read()
    
    # Add call to wine_arm_cpuid_breakpoints_for_thread after load_main_exe in build_initial_params
    anchor = '    status = load_main_exe( &nt_name, 0, module );\n    if (status)  /* try launching it through start.exe */'
    
    new = '''    status = load_main_exe( &nt_name, 0, module );

    /* Anti-VM: arm cpuid breakpoints for main thread after main exe is loaded */
    if (NT_SUCCESS(status) && wine_no_virtual_requested)
    {
        extern void wine_arm_cpuid_breakpoints_for_thread(void);
        wine_arm_cpuid_breakpoints_for_thread();
    }

    if (status)  /* try launching it through start.exe */'''
    
    if anchor in content:
        content = content.replace(anchor, new)
    else:
        print("ERROR: env anchor not found")
        return False
    
    with open(path, 'w') as f:
        f.write(content)
    print("env.c patched OK")
    return True


def patch_ntdll_spec():
    path = 'dlls/ntdll/ntdll.spec'
    with open(path) as f:
        content = f.read()
    
    # Add export for wine_arm_cpuid_breakpoints_for_thread
    anchor = '@ stdcall LdrUnloadDll(ptr)\n@ stub LdrUnloadDll32\n@ stdcall LdrVerifyMappedModuleMatchesChecksum(ptr long ptr)\n'
    
    new = anchor + '@ stdcall wine_arm_cpuid_breakpoints_for_thread()\n'
    
    if anchor in content:
        content = content.replace(anchor, new)
    else:
        print("ERROR: ntdll.spec anchor not found")
        return False
    
    with open(path, 'w') as f:
        f.write(content)
    print("ntdll.spec patched OK")
    return True


# Apply all patches
if __name__ == '__main__':
    ok = True
    ok &= patch_virtual_c()
    ok &= patch_signal_x86_64_c()
    ok &= patch_loader_c()
    ok &= patch_env_c()
    ok &= patch_ntdll_spec()
    if ok:
        print("\\nAll patches applied successfully!")
    else:
        print("\\nSome patches failed!")
        sys.exit(1)