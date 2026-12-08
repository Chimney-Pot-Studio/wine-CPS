#!/usr/bin/env python3
"""Move anti-VM globals to top of loader.c (before load_main_exe at ~1832)
and fix server.c extern."""

path = 'dlls/ntdll/unix/loader.c'
src = open(path).read()

# 1) remove the late definitions
late = '''/* Anti-VM globals */
int wine_no_virtual_requested = 0;
void *main_module_base = NULL;
SIZE_T main_module_size = 0;

'''
assert late in src, "late globals block not found"
src = src.replace(late, '', 1)

# 2) insert right after the WINE_DEFAULT_DEBUG_CHANNEL line near top of file
anchor = 'WINE_DEFAULT_DEBUG_CHANNEL(loader);\n'
assert anchor in src, "debug channel anchor not found"
src = src.replace(anchor, anchor + '''
/* Anti-VM globals (needed early: load_main_exe uses them) */
int wine_no_virtual_requested = 0;
void *main_module_base = NULL;
SIZE_T main_module_size = 0;
''', 1)

open(path, 'w').write(src)
print("loader.c: globals moved to top")

# ---- server.c: add extern declaration ----
path = 'dlls/ntdll/unix/server.c'
src = open(path).read()

anchor = 'WINE_DEFAULT_DEBUG_CHANNEL(server);\n'
assert anchor in src, "server debug channel anchor not found"
src = src.replace(anchor, anchor + '''
/* Anti-VM: set by the loader when --no-virtual was given */
extern int wine_no_virtual_requested;
''', 1)
open(path, 'w').write(src)
print("server.c: extern OK")
