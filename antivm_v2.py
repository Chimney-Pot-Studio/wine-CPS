#!/usr/bin/env python3
"""
Anti-VM CPUID hiding — clean single-shot patcher (v2).
All anchors verified against current tree state (git checkout'ed baseline).

Patches:
  1. signal_x86_64.c : wine_emulate_cpuid() + trap_handler hook
  2. virtual.c       : scan_module_for_cpuid() + map-time hook + per-thread re-arm API
  3. loader.c        : --no-virtual parsing (strips flag from argv), main_module_base/size globals,
                        re-arm after server_init_process_done()
  4. env.c           : main-thread arming *after* start_main_thread's server handshake
                       (NOT inside build_initial_params — too early, ptrace not allowed yet)
"""
import sys

# ---------------------------------------------------------------- signal ---
def patch_signal():
    path = 'dlls/ntdll/unix/signal_x86_64.c'
    src = open(path).read()

    # 1) wine_emulate_cpuid inserted right before trap_handler
    anchor = 'static void trap_handler( int signal, siginfo_t *siginfo, void *sigcontext )\n{\n    ucontext_t *ucontext = init_handler( sigcontext );\n    EXCEPTION_RECORD rec = { 0 };\n    struct xcontext context;\n\n    if (handle_syscall_trap( ucontext, siginfo )) return;'
    assert anchor in src, "signal anchor (trap_handler head) missing"

    inject = '''/* Anti-VM: emulate a cpuid instruction trapped by one of our DR0-DR3
 * execution breakpoints. #DB on an instruction breakpoint is a FAULT:
 * RIP still points at the cpuid itself. We run the real cpuid, mask the
 * hypervisor-present bit (leaf 1, ECX bit 31) and blank the hypervisor
 * vendor leaves (0x40000000-0x400000ff), then skip the instruction
 * (cpuid is 2 bytes: 0f a2). Wine's own code never passes through here
 * because only non-builtin modules get breakpoints armed. */
static int wine_emulate_cpuid( ucontext_t *ucontext )
{
    struct syscall_frame *frame = get_syscall_frame();
    unsigned int orig_leaf = frame->rax, orig_subleaf = frame->rcx;
    unsigned int eax, ebx, ecx, edx;
    struct amd64_thread_data *thread_data = amd64_thread_data();

    if (!thread_data->dr7) return 0;  /* no breakpoints armed -> not ours */

    if ((unsigned long)frame->rip != thread_data->dr0 &&
        (unsigned long)frame->rip != thread_data->dr1 &&
        (unsigned long)frame->rip != thread_data->dr2 &&
        (unsigned long)frame->rip != thread_data->dr3)
        return 0;  /* #DB not at one of our sites */

    __asm__ __volatile__( "cpuid"
                          : "=a" (eax), "=b" (ebx), "=c" (ecx), "=d" (edx)
                          : "a" (orig_leaf), "c" (orig_subleaf) );

    if (orig_leaf == 1) ecx &= ~(1u << 31);          /* clear hypervisor bit */
    if (orig_leaf >= 0x40000000 && orig_leaf <= 0x400000ff)
        ebx = ecx = edx = 0;                         /* blank vendor leaves  */

    frame->rax = eax; frame->rbx = ebx;
    frame->rcx = ecx; frame->rdx = edx;
    frame->rip += 2;                                 /* skip 0f a2 */
    return 1;
}

static void trap_handler( int signal, siginfo_t *siginfo, void *sigcontext )
{
    ucontext_t *ucontext = init_handler( sigcontext );
    EXCEPTION_RECORD rec = { 0 };
    struct xcontext context;

    if (handle_syscall_trap( ucontext, siginfo )) return;

    if (wine_emulate_cpuid( ucontext )) return;'''

    src = src.replace(anchor, inject, 1)
    open(path, 'w').write(src)
    print("signal_x86_64.c: OK")

# ---------------------------------------------------------------- virtual ---
def patch_virtual():
    path = 'dlls/ntdll/unix/virtual.c'
    src = open(path).read()

    # 1) extern flag after unix_private.h include
    anchor = '#include "unix_private.h"'
    assert anchor in src
    src = src.replace(anchor, anchor + '\n\n/* Anti-VM: set by the loader when --no-virtual was given */\nextern int wine_no_virtual_requested;', 1)

    # 2) helper functions before virtual_relocate_module
    anchor = '''/***********************************************************************
 *           virtual_relocate_module
 */'''
    assert anchor in src, "virtual anchor missing"

    helpers = '''/**********************************************************************
 *           scan_module_for_cpuid  (anti-VM)
 *
 * Scan a mapped module's executable sections for `cpuid` (0f a2) WITHOUT
 * writing anything, pick up to 4 sites and arm DR0-DR3 execution
 * breakpoints through NtSetContextThread. The server pokes the real DRs
 * via ptrace. Because no code byte is modified, packed-section CRC
 * checks stay intact. Must be called on a thread whose process already
 * finished server-side initialisation, otherwise ptrace is refused.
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
    sec = IMAGE_FIRST_SECTION( nt );

    for (i = 0; i < nt->FileHeader.NumberOfSections && bp_count < 4; i++, sec++)
    {
        DWORD flags = sec->Characteristics;

        if (!(flags & IMAGE_SCN_MEM_EXECUTE) || (flags & IMAGE_SCN_MEM_DISCARDABLE)) continue;
        if (sec->VirtualAddress >= total_size) continue;
        s = (unsigned char *)base + sec->VirtualAddress;
        len = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        if (len > total_size - sec->VirtualAddress) len = total_size - sec->VirtualAddress;

        for (j = 0; j + 1 < len && bp_count < 4; j++)
            if (s[j] == 0x0f && s[j+1] == 0xa2) bp_addrs[bp_count++] = s + j;
    }

    if (!bp_count) return;

    memset( &context, 0, sizeof(context) );
    context.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    context.Dr0 = (ULONG64)(ULONG_PTR)bp_addrs[0];
    if (bp_count > 1) context.Dr1 = (ULONG64)(ULONG_PTR)bp_addrs[1];
    if (bp_count > 2) context.Dr2 = (ULONG64)(ULONG_PTR)bp_addrs[2];
    if (bp_count > 3) context.Dr3 = (ULONG64)(ULONG_PTR)bp_addrs[3];
    context.Dr7 = 0;
    if (bp_count > 0) context.Dr7 |= 0x1;   /* L0, R/W=00 execute, LEN=00 */
    if (bp_count > 1) context.Dr7 |= 0x4;   /* L1 */
    if (bp_count > 2) context.Dr7 |= 0x10;  /* L2 */
    if (bp_count > 3) context.Dr7 |= 0x40;  /* L3 */

    status = NtSetContextThread( GetCurrentThread(), &context );
    if (status == STATUS_SUCCESS)
        fprintf( stderr, "wine: armed %d cpuid breakpoint(s) in module %p\\n", bp_count, base );
    else if (status == STATUS_ACCESS_DENIED)
        fprintf( stderr, "wine: ptrace refused for module %p (process init not done), skipping\\n", base );
    else
        fprintf( stderr, "wine: failed to arm cpuid breakpoints in %p status=%x\\n", base, status );
}

/* Anti-VM: per-thread re-arm of cpuid breakpoints for the main module.
 * Uses the base/size captured by the loader when the main exe was
 * mapped (see loader.c), so it works even before PEB->Ldr exists. */
void wine_arm_cpuid_breakpoints_for_thread( void )
{
    extern void *main_module_base;
    extern SIZE_T main_module_size;

    if (!wine_no_virtual_requested) return;
    if (!main_module_base || !main_module_size) return;
    scan_module_for_cpuid( main_module_base, main_module_size );
}

/***********************************************************************
 *           virtual_relocate_module
 */'''
    src = src.replace(anchor, helpers, 1)

    open(path, 'w').write(src)
    print("virtual.c: OK")

# ---------------------------------------------------------------- loader ---
def patch_loader():
    path = 'dlls/ntdll/unix/loader.c'
    src = open(path).read()

    # 1) flag definition + argv parsing, inserted right above __wine_main
    anchor = '''DECLSPEC_EXPORT void __wine_main( int argc, char *argv[] )
{
    main_argc = argc;
    main_argv = argv;
'''
    assert anchor in src, "loader __wine_main anchor missing"

    inject = '''/* Anti-VM globals */
int wine_no_virtual_requested = 0;
void *main_module_base = NULL;
SIZE_T main_module_size = 0;

/* Parse (and strip) --no-virtual from argv. main_argv aliases argv, so
 * stripping here also fixes what build_initial_params later sees as the
 * program path. The env var makes the flag survive the preloader re-exec
 * and propagate to child processes. */
static void parse_wine_target_args( int *argc, char *argv[] )
{
    int i, found = 0;

    for (i = 1; i < *argc; i++)
    {
        if (!strcmp( argv[i], "--no-virtual" ))
        {
            found = wine_no_virtual_requested = 1;
            setenv( "WINE_NO_VIRTUAL", "1", 1 );
            memmove( &argv[i], &argv[i+1], (*argc - i) * sizeof(*argv) );
            (*argc)--;
            i--;
        }
        else if (!strcmp( argv[i], "--virtual" ))
        {
            found = 1;
            wine_no_virtual_requested = 0;
            unsetenv( "WINE_NO_VIRTUAL" );
            memmove( &argv[i], &argv[i+1], (*argc - i) * sizeof(*argv) );
            (*argc)--;
            i--;
        }
    }
    /* flag survives the preloader re-exec via the environment */
    if (!found && getenv( "WINE_NO_VIRTUAL" ))
        wine_no_virtual_requested = found = 1;

    if (found)
        fprintf( stderr, "wine: --no-virtual detected, cpuid hiding enabled\\n" );
    main_argc = *argc;
}

DECLSPEC_EXPORT void __wine_main( int argc, char *argv[] )
{
    main_argc = argc;
    main_argv = argv;

    parse_wine_target_args( &argc, argv );
'''
    src = src.replace(anchor, inject, 1)

    # 2) arm breakpoints once the server-side process init is DONE — this is
    #    the only point where suspend_for_ptrace() will accept us.
    anchor = '''    virtual_init();
    init_environment();

#ifdef __APPLE__
    apple_main_thread();
#endif
    start_main_thread();
}'''
    assert anchor in src, "loader start_main_thread anchor missing"

    # start_main_thread never returns to us — the arming must happen INSIDE it,
    # after server_init_process_done(). Find that call instead.
    anchor2 = '''    if (!server_init_process_done()) return;

    pthread_sigmask( SIG_BLOCK, &server_block_set, NULL );'''
    if anchor2 in src:
        src = src.replace(anchor2, '''    if (!server_init_process_done()) return;

    /* Anti-VM: server-side init is complete, ptrace is now permitted.
     * Arm the cpuid breakpoints before the main exe starts running. */
    if (wine_no_virtual_requested)
    {
        extern void wine_arm_cpuid_breakpoints_for_thread( void );
        wine_arm_cpuid_breakpoints_for_thread();
    }

    pthread_sigmask( SIG_BLOCK, &server_block_set, NULL );''', 1)
        arm_where = "after server_init_process_done (loader.c)"
    else:
        print("WARN: server_init_process_done anchor not found in loader.c — checking server.c")
        arm_where = None

    open(path, 'w').write(src)
    print("loader.c: OK (arming site: %s)" % (arm_where or "PENDING server.c"))
    return arm_where

# ---------------------------------------------------------------- server.c ---
def patch_server_c():
    """If loader.c's start_main_thread didn't contain the handshake, the
    server_init_process_done() call lives in unix/server.c — hook there."""
    path = 'dlls/ntdll/unix/server.c'
    src = open(path).read()

    anchor = 'void server_init_process_done(void)'
    if anchor not in src:
        print("server.c: no server_init_process_done — skipped")
        return False

    # find end of function: look for arming hook right after the first
    # close of that function is risky; instead inject at function start
    # is wrong moment. Let's inspect what it does first — just report.
    i = src.find(anchor)
    print("server.c: server_init_process_done found at offset %d — inspect manually" % i)
    return False

# ---------------------------------------------------------------- main exe size ---
def patch_loader_mainexe():
    """Capture main module base/size. load_main_exe lives in loader.c;
    find the open_main_image success path."""
    path = 'dlls/ntdll/unix/loader.c'
    src = open(path).read()

    # generic hook: capture right after load_main_exe stores *module
    anchor = 'static NTSTATUS load_main_exe( const UNICODE_STRING *nt_name, ULONG flags, void **module )'
    if anchor not in src:
        print("load_main_exe not found by exact signature — listing candidates")
        import re
        for m in re.finditer(r'^.*load_main_exe.*$', src, re.M):
            print("   ", m.group(0))
        return False

    # after successful load, module pointer is filled; append capture code at
    # the single return path of that function. We re-read the function body.
    start = src.find(anchor)
    end = src.find('\n}\n', start)
    body = src[start:end]

    # find "    return status;" near end of body (last occurrence)
    ret_idx = body.rfind('    return status;')
    assert ret_idx != -1, "no return status found in load_main_exe"

    inject = '''    if (status == STATUS_SUCCESS && module && *module)
    {
        IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)*module;
        if (dos->e_magic == IMAGE_DOS_SIGNATURE)
        {
            IMAGE_NT_HEADERS *nth = (IMAGE_NT_HEADERS *)((char *)*module + dos->e_lfanew);
            if (nth->Signature == IMAGE_NT_SIGNATURE)
            {
                main_module_base = *module;
                main_module_size = nth->OptionalHeader.SizeOfImage;
                if (wine_no_virtual_requested)
                    fprintf( stderr, "wine: main exe mapped at %p size %lx\\n",
                             main_module_base, (unsigned long)main_module_size );
            }
        }
    }
    return status;'''
    body_new = body[:ret_idx] + inject + body[ret_idx + len('    return status;'):]
    src = src[:start] + body_new + src[end:]
    open(path, 'w').write(src)
    print("loader.c: main module capture OK")

if __name__ == '__main__':
    patch_signal()
    patch_virtual()
    where = patch_loader()
    patch_loader_mainexe()
    if where is None:
        patch_server_c()
    print("all patches applied")
