#!/usr/bin/env python3
"""v2 follow-up: (a) hook arming into server.c after init_process_done RPC;
(b) capture main module base/size with the REAL load_main_exe signature."""

path = 'dlls/ntdll/unix/server.c'
src = open(path).read()

anchor = '''    assert( !status );
    signal_start_thread( main_image_info.TransferAddress, peb, suspend, NtCurrentTeb() );
}'''
assert anchor in src, "server.c tail anchor missing"

inject = '''    assert( !status );

    /* Anti-VM: the server has now marked process init as done, which is the
     * first moment suspend_for_ptrace() will accept a PTRACE_ATTACH for this
     * thread. Arm the DR0-DR3 cpuid breakpoints before the main exe runs. */
    if (wine_no_virtual_requested)
    {
        extern void wine_arm_cpuid_breakpoints_for_thread( void );
        wine_arm_cpuid_breakpoints_for_thread();
    }

    signal_start_thread( main_image_info.TransferAddress, peb, suspend, NtCurrentTeb() );
}'''
src = src.replace(anchor, inject, 1)
open(path, 'w').write(src)
print("server.c: arming hook OK")

# ---- main module capture with correct signature ----
path = 'dlls/ntdll/unix/loader.c'
src = open(path).read()

anchor = 'NTSTATUS load_main_exe( UNICODE_STRING *nt_name, USHORT load_machine, void **module )'
assert anchor in src, "load_main_exe signature not found"
start = src.find(anchor)
# function body ends at first "\n}\n" after start
end = src.find('\n}\n', start)
body = src[start:end]

ret_idx = body.rfind('    return status;')
assert ret_idx != -1, "no 'return status;' in load_main_exe body"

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

body = body[:ret_idx] + inject + body[ret_idx + len('    return status;'):]
src = src[:start] + body + src[end:]
open(path, 'w').write(src)
print("loader.c: main module capture OK")
