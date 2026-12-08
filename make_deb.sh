#!/bin/bash
# make_deb.sh - 把我们的 wine 打成 deb 并装进 WSL
#
# 打包内容 (只装运行时必需, 排除 .o 中间件):
#   /usr/lib/wine/x86_64-unix/     ← 34 个 .so (unix 后端)
#   /usr/lib/wine/x86_64-windows/  ← 1254 个 fake PE dll
#   /usr/lib/wine/i386-unix|i386-windows ← 32 位支持 (如存在)
#   /usr/lib/wine/wine/            ← wine.inf 等数据
#   /usr/bin/                      ← loader/wine, wine64, wineserver
#   /usr/lib/wine/tools/           ← winegcc/winebuild (可选)
#
# 用法:
#   RELEASE=1 ./make_deb.sh          # release 构建 (静默日志, 去日志格式串) + 打包
#   SKIP_BUILD=1 ./make_deb.sh       # 不重编, 用现有产物
#   INSTALL=1 ./make_deb.sh          # 打包后 dpkg -i
set -euo pipefail

WINE_SRC=/projects/wine
PKGNAME=wine-wine-nt
PKGVER=11.0-20
ARCH=amd64
OUT=/mnt/d/packages
STAGE=/tmp/wine_deb_stage
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

mkdir -p "$OUT"

echo "=== [1/6] 前置检查 ==="
[ -x "$WINE_SRC/loader/wine" ] || { echo "FAIL: loader/wine 不存在"; exit 1; }
[ -f "$WINE_SRC/dlls/ntdll/ntdll.so" ] || { echo "FAIL: ntdll.so 不存在"; exit 1; }

# 记录 ntdll.so 大小/时间 (验证 deb 里的确实是新构建)
ls -la "$WINE_SRC/dlls/ntdll/ntdll.so"
NT_SIZE=$(stat -c %s "$WINE_SRC/dlls/ntdll/ntdll.so")

echo
echo "=== [2/6] (可选) release 重建 ==="
if [ -n "${RELEASE:-}" ] && [ -z "${SKIP_BUILD:-}" ]; then
    echo "RELEASE=1: 重编 wine_nt bridge (NDEBUG + 去日志格式串)"
    RELEASE=1 bash "$WINE_SRC/build_wine_nt.sh" || echo "WARN: 重建失败, 用现有产物"
    NEW_SIZE=$(stat -c %s "$WINE_SRC/dlls/ntdll/ntdll.so")
    echo "ntdll.so: ${NT_SIZE} -> ${NEW_SIZE}"
fi

echo
echo "=== [3/6] 组装 stage 目录 ==="
sudo rm -rf "$STAGE"
mkdir -p "$STAGE/DEBIAN" "$STAGE/usr/lib/wine" "$STAGE/usr/bin"

# --- control ---
cat > "$STAGE/DEBIAN/control" <<EOF
Package: ${PKGNAME}
Version: ${PKGVER}
Section: otherosfs
Priority: optional
Architecture: ${ARCH}
Essential: no
Maintainer: Hermes <hermes@local>
Installed-Size: 0
Depends: __SHLIB_DEPS__
Provides: wine (= ${PKGVER}), wine64 (= ${PKGVER})
Conflicts: wine, wine64, wine-stable
Replaces: wine, wine64
Description: Wine 11.0 with wine_nt driver runtime
 Custom Wine build carrying the wine_nt kernel-driver runtime:
 loads real Windows .sys PE files, rebinds IAT to our native NT-API
 implementations, and forwards privileged operations to an optional
 kernel module (wine_ko_backend).
 .
 Includes: driver signature verification, load policy, 3-level logging
 (-D / --pf), ISR/DPC threads for interrupt delivery.
EOF

# --- conffiles: 策略标记不覆盖用户选择 ---
# (AllowUnsigned 文件由 winecfg/runtime 管理, 不作为 conffile)

# --- preinst: 停 wineserver, 备份旧 ntdll.so ---
cat > "$STAGE/DEBIAN/preinst" <<'EOF'
#!/bin/bash
set -e
if command -v wineserver >/dev/null 2>&1; then
    wineserver -k 2>/dev/null || true
fi
# 备份 (保险, 若有旧版)
if [ -f /usr/lib/wine/x86_64-unix/ntdll.so ]; then
    cp -a /usr/lib/wine/x86_64-unix/ntdll.so /usr/lib/wine/x86_64-unix/ntdll.so.bak.$(date +%s) || true
fi
exit 0
EOF

# --- postinst: 刷新符号链接 ---
cat > "$STAGE/DEBIAN/postinst" <<'EOF'
#!/bin/bash
set -e
# 确保 bin 链接指向本包
for t in wine wine64; do
    if [ -L "/usr/bin/$t" ] && [ "$(readlink -f /usr/bin/$t)" = "/usr/lib/wine/wine-$t" ]; then
        :
    fi
done
# ldconfig (有新的 .so)
command -v ldconfig >/dev/null 2>&1 && ldconfig || true
echo "wine-wine-nt installed. Verify: wine --version"
exit 0
EOF

# --- prerm: 停服务 ---
cat > "$STAGE/DEBIAN/prerm" <<'EOF'
#!/bin/bash
set -e
command -v wineserver >/dev/null 2>&1 && wineserver -k 2>/dev/null || true
exit 0
EOF
chmod 755 "$STAGE/DEBIAN/preinst" "$STAGE/DEBIAN/postinst" "$STAGE/DEBIAN/prerm"


# --- unix 后端 (.so) ---
echo "  copying x86_64-unix (flat layout)..."
mkdir -p "$STAGE/usr/lib/wine/x86_64-unix"
# ntdll 的 init_paths() 期望 $dll_dir/<lib>.so 扁平结构,
# 保留 dlls/<name>/<name>.so 的子目录会让 loader 找不到 ntdll.so.
( cd "$WINE_SRC/dlls" && find . -name '*.so' -type f | while read -r f; do
      cp "$f" "$STAGE/usr/lib/wine/x86_64-unix/$(basename "$f")"
  done )

echo "  copying x86_64-windows (PE fake dll, flat)..."
mkdir -p "$STAGE/usr/lib/wine/x86_64-windows"
( cd "$WINE_SRC/dlls" && find . -path '*/x86_64-windows/*.dll' -type f | while read -r f; do
      cp "$f" "$STAGE/usr/lib/wine/x86_64-windows/$(basename "$f")"
  done )

# 32 位 (若有)
if ls "$WINE_SRC"/dlls/*/i386-windows/*.dll >/dev/null 2>&1; then
    echo "  copying i386-windows (flat)..."
    mkdir -p "$STAGE/usr/lib/wine/i386-windows"
    ( cd "$WINE_SRC/dlls" && find . -path '*/i386-windows/*.dll' -type f | while read -r f; do
          cp "$f" "$STAGE/usr/lib/wine/i386-windows/$(basename "$f")"
      done )
fi
if find "$WINE_SRC/dlls" -name '*-32.so' -o -name 'i386*.so' 2>/dev/null | grep -q .; then
    echo "  copying i386 unix libs..."
    mkdir -p "$STAGE/usr/lib/wine/i386-unix"
    ( cd "$WINE_SRC/dlls" && find . -name '*-32.so' -type f -print0 \
        | xargs -0 -I{} sh -c 'mkdir -p "$0/$(dirname "{}")" && cp "{}" "$0/{}"' "$STAGE/usr/lib/wine/i386-unix" ) || true
fi

# --- programs/ (winecfg, notepad, regedit 等 135 个 PE 工具) ---
echo "  copying programs/ (flat)..."
mkdir -p "$STAGE/usr/lib/wine/x86_64-windows"
for arch in i386-windows x86_64-windows; do
  ( cd "$WINE_SRC/programs" && find . -path "*/$arch/*.exe" -type f | while read -r f; do
        cp "$f" "$STAGE/usr/lib/wine/x86_64-windows/$(basename "$f")"
    done )
done

# --- /usr/bin/ 下为每个工具建 launcher ---
# 为什么用 wrapper 脚本而不是 symlink (2026-12-06 实测结论):
#   wine-preloader (loader/preloader.c:1411) 要求 argv[1] 为 wine 二进制路径.
#   symlink 名不含 "wine" 时, preloader 参数栈构造错位 -> SIGSEGV.
#   wrapper 显式 exec "<wine> <tool.exe> $@" 则完全避开.
echo "  creating tool launchers (winecfg, notepad, ...)..."
write_wrapper()
{
    # $1 = 入口名, $2 = 目标 PE
    printf '#!/bin/sh\n# wine_nt tool launcher (auto-generated by make_deb.sh)\nexec /usr/lib/wine/x86_64-unix/wine "%s" "$@"\n' "$2" > "$STAGE/usr/bin/$1"
    chmod 755 "$STAGE/usr/bin/$1"
}
( cd "$STAGE/usr/lib/wine/x86_64-windows"
  for exe in $(find . -name '*.exe' -type f); do
      name=$(basename "$exe")
      base=${name%.exe}
      write_wrapper "$name" "$name"
      # 裸名 (直接敲 winecfg). 绝不覆盖系统已有命令.
      if [ -z "${SKIP_BARE:-}" ] \
         && [ ! -e "/usr/bin/$base" ] \
         && [ ! -e "/usr/local/bin/$base" ] \
         && [ ! -e "/bin/$base" ] \
         && [ ! -e "/sbin/$base" ] \
         && ! dpkg -S "/usr/bin/$base" >/dev/null 2>&1; then
          write_wrapper "$base" "$name"
      fi
  done
  # .com 工具
  for com in $(find . -name '*.com' -type f 2>/dev/null); do
      name=$(basename "$com")
      base=${name%.com}
      write_wrapper "$name" "$name"
      if [ -z "${SKIP_BARE:-}" ] && [ ! -e "/usr/bin/$base" ]; then
          write_wrapper "$base" "$name"
      fi
  done
)
N_TOOLS=$(ls "$STAGE/usr/bin" | wc -l)
echo "  -> $N_TOOLS launchers in /usr/bin/"

# --- 数据文件 (wine.inf, fonts, nls) ---
echo "  copying data (wine.inf, fonts, nls)..."
mkdir -p "$STAGE/usr/lib/wine/wine"
cp -a "$WINE_SRC/loader/wine.inf" "$STAGE/usr/lib/wine/wine/" 2>/dev/null || true
# nls/fonts 属数据, 装到 /usr/share/wine/ (与 loader 的
# build_relative_path(dll_dir, LIBDIR "/wine", DATADIR "/wine") 一致)
mkdir -p "$STAGE/usr/share/wine"
[ -d "$WINE_SRC/fonts" ] && cp -a "$WINE_SRC/fonts" "$STAGE/usr/share/wine/" || true
[ -d "$WINE_SRC/nls" ]   && cp -a "$WINE_SRC/nls"   "$STAGE/usr/share/wine/" || true
[ -f "$WINE_SRC/loader/wine.inf" ] && cp -a "$WINE_SRC/loader/wine.inf" "$STAGE/usr/share/wine/" 2>/dev/null || true

# --- 可执行 ---
# 关键布局 (与上游 wine 一致):
#   loader 必须装在 $dll_dir/ 下 (即 x86_64-unix/wine), 因为 ntdll 的
#   init_paths() 用 dladdr(init_paths) 拿 ntdll.so 的目录反推 dll_dir.
#   若把 loader 放 /usr/lib/wine/wine-x86_64, realpath 后 dirname 少了
#   x86_64-unix 一级, remove_tail() 失败 → dll_dir 错 → loader 找不到 ntdll.so.
echo "  copying executables (official layout: x86_64-unix/wine)..."
mkdir -p "$STAGE/usr/lib/wine/x86_64-unix"
cp -a "$WINE_SRC/loader/wine"            "$STAGE/usr/lib/wine/x86_64-unix/wine"
cp -a "$WINE_SRC/loader/wine-preloader"  "$STAGE/usr/lib/wine/x86_64-unix/wine-preloader" 2>/dev/null || true
cp -a "$WINE_SRC/server/wineserver"      "$STAGE/usr/lib/wine/x86_64-unix/wineserver" 2>/dev/null || true
# 兼容旧路径 (某些脚本写死 wine-x86_64)
ln -sf /usr/lib/wine/x86_64-unix/wine    "$STAGE/usr/lib/wine/wine-x86_64"
ln -sf /usr/lib/wine/x86_64-unix/wineserver "$STAGE/usr/lib/wine/wineserver-x86_64" 2>/dev/null || true

# /usr/bin/ 入口
ln -sf /usr/lib/wine/x86_64-unix/wine    "$STAGE/usr/bin/wine"
ln -sf /usr/lib/wine/x86_64-unix/wine    "$STAGE/usr/bin/wine64"
ln -sf /usr/lib/wine/x86_64-unix/wineserver "$STAGE/usr/bin/wineserver" 2>/dev/null || true

echo "  computing shlibs deps (dpkg-shlibdeps)..."
# dpkg-shlibdeps 需要 debian/control; STAGE 里造一个临时的, 用完删除
mkdir -p "$STAGE/debian"
cat > "$STAGE/debian/control" <<CTRLEOF
Source: ${PKGNAME}
Package: ${PKGNAME}
Version: ${PKGVER}
Architecture: ${ARCH}
CTRLEOF
SHLIB_DEPS=$(cd "$STAGE" && dpkg-shlibdeps -O --ignore-missing-info \
    $(find usr/lib/wine/x86_64-unix -name '*.so' | sed 's/^/-e/') 2>/dev/null \
    | sed -n 's/^shlibs:Depends=//p')
rm -rf "$STAGE/debian"
if [ -z "$SHLIB_DEPS" ]; then
    echo "  WARN: shlibdeps failed, falling back to libc6"
    SHLIB_DEPS="libc6"
fi
echo "  shlibs:Depends = $SHLIB_DEPS"
sed -i "s|^Depends: .*|Depends: $SHLIB_DEPS|" "$STAGE/DEBIAN/control"

echo
echo "=== [4/6] 大小统计 ==="
# du -s 输出已是 KB (不要 /1024)
SIZE_KB=$(du -s "$STAGE" | cut -f1)
sed -i "s/^Installed-Size: .*/Installed-Size: $SIZE_KB/" "$STAGE/DEBIAN/control"
du -sh "$STAGE"
echo "Installed-Size: $SIZE_KB KB"

echo
echo "=== [5/6] 构建 deb ==="
DEB="${OUT}/${PKGNAME}_${PKGVER}_${ARCH}.deb"
rm -f "$DEB"
sudo fakeroot dpkg-deb --build --root-owner-group "$STAGE" "$DEB"
ls -la "$DEB"

echo
echo "=== [6/6] 验证 deb 内容 ==="
echo "ntdll.so in deb:"
sudo dpkg-deb -c "$DEB" | grep -E "ntdll\.so$|wine-x86_64$|wineserver" | head -10
echo
echo "文件总数: $(sudo dpkg-deb -c "$DEB" | wc -l)"

echo
echo "=== 打包完成 ==="
echo "  deb: $DEB"
echo "  大小: $(du -h "$DEB" | cut -f1)"
echo
if [ -n "${INSTALL:-}" ]; then
    echo "=== 安装 ==="
    sudo dpkg -i "$DEB"
    echo
    wine --version
    echo
    echo "验证驱动运行时:"
    WINE_NT_RUN_ANYWAY=1 wine /mnt/d/wine_nt/test/winapp_test.exe 2>&1 | tail -6
else
    echo "安装: sudo dpkg -i $DEB"
fi