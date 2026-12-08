#!/bin/bash
# build_wine_nt.sh - 编译 wine_nt 驱动运行时 bridge 并链接进 ntdll.so
#
# 用法: cd /projects/wine && ./build_wine_nt.sh
#
# 产物: dlls/ntdll/ntdll.so (含 wine_nt_* 模块)
# 备份: 自动备份原 ntdll.so 到 /mnt/d/backups/
set -e
cd "$(dirname "$0")"

KDIR=/mnt/d/wine_nt/../wine_sys_loader

# RELEASE=1 -> NDEBUG + 抹掉 FULL 级日志格式串 (strings 翻不到)
extra=""
[ -n "$RELEASE" ] && extra="-DNDEBUG -DWINE_NT_LOG_COMPILE_LEVEL=1"
CFLAGS="-m64 -c -Idlls/ntdll -Iinclude -D__WINESRC__ -DLTC_NO_PROTOTYPES \
  -DLTC_SOURCE -D_NTSYSTEM_ -D_ACRTIMP= -DWINBASEAPI= -DWINE_UNIX_LIB \
  -I/usr/include/x86_64-linux-gnu -Wall -pipe -fcf-protection=none -fvisibility=hidden \
  -fno-stack-protector -fno-strict-aliasing -gdwarf-4 -fPIC -fasynchronous-unwind-tables \
  -g -O2 $extra"

WNT_SRCS="wine_nt.c wine_nt_impl.c wine_nt_pe_load.c wine_nt_iat_bind.c \
          wine_nt_ntapi.c wine_nt_ntapi_table.c wine_nt_drvrun.c \
          wine_nt_ko.c wine_nt_irq.c wine_nt_log.c wine_nt_sign.c \
          wine_nt_ca.c wine_nt_ca_store.c wine_nt_policy.c"

echo "[1/5] compiling wine_nt modules"
for src in $WNT_SRCS; do
    echo "  CC $src"
    gcc $CFLAGS -o dlls/ntdll/unix/${src%.c}.o dlls/ntdll/unix/$src
done

echo "[2/5] assembling MS->SysV thunk"
gcc -m64 -c -o dlls/ntdll/unix/wine_nt_dbgprint.o dlls/ntdll/unix/wine_nt_dbgprint.S

echo "[3/5] recompiling wine patches (file.c server.c loader.c)"
for src in file.c server.c; do
    echo "  CC $src"
    gcc $CFLAGS -o dlls/ntdll/unix/${src%.c}.o dlls/ntdll/unix/$src
done
# loader.c has extra -D flags from the autotools build; use wine's own make
echo "  CC loader.c (via make)"
make dlls/ntdll/unix/loader.o >/dev/null

echo "[4/5] linking ntdll.so"
WINE_OBJS="dlls/ntdll/unix/cdrom.o dlls/ntdll/unix/debug.o dlls/ntdll/unix/env.o \
  dlls/ntdll/unix/file.o dlls/ntdll/unix/loader.o dlls/ntdll/unix/loadorder.o \
  dlls/ntdll/unix/process.o dlls/ntdll/unix/registry.o dlls/ntdll/unix/security.o \
  dlls/ntdll/unix/serial.o dlls/ntdll/unix/server.o dlls/ntdll/unix/signal_arm.o \
  dlls/ntdll/unix/signal_arm64.o dlls/ntdll/unix/signal_i386.o \
  dlls/ntdll/unix/signal_x86_64.o dlls/ntdll/unix/socket.o dlls/ntdll/unix/sync.o \
  dlls/ntdll/unix/system.o dlls/ntdll/unix/tape.o dlls/ntdll/unix/thread.o \
  dlls/ntdll/unix/virtual.o dlls/ntdll/unix/version.o"
WNT_OBJS="dlls/ntdll/unix/wine_nt.o $(for s in $WNT_SRCS; do [ "$s" = "wine_nt.c" ] && continue; echo dlls/ntdll/unix/${s%.c}.o; done) dlls/ntdll/unix/wine_nt_dbgprint.o"

gcc -m64 -o /tmp/ntdll.so -shared -Wl,-Bsymbolic -Wl,-soname,ntdll.so -Wl,-z,defs \
    $WINE_OBJS $WNT_OBJS -static-libgcc -lunwind -lssl -lcrypto -lpthread

echo "[5/5] installing (backup first)"
BK=/mnt/d/backups/ntdll.so.orig.$(date +%F_%H%M%S)
[ -f dlls/ntdll/ntdll.so.orig ] || true
cp -a dlls/ntdll/ntdll.so "$BK" 2>/dev/null || true
cp /tmp/ntdll.so dlls/ntdll/ntdll.so
ls -la dlls/ntdll/ntdll.so
echo "OK (backup: $BK)"