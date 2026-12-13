Name:           wine-cps
Version:        11.0
Release:        20%{?dist}
Summary:        CPS Wine - Wine 11.0 with Windows kernel driver runtime

License:        LGPL-2.1
URL:            https://github.com/Chimney-Pot-Studio/wine-CPS
BuildArch:      x86_64

# 运行时依赖由 rpm 自动推导 (依赖生成器), 这里只补 rpm 推导不出的:
Requires:       glibc
Requires:       openssl-libs
Requires:       libgcc
Requires:       libstdc++
Requires:       zlib

%global starchroot %{_tmppath}/%{NAME}-root

%description
Full Wine 11.0 source tree with CPS customizations:

Ring 3 driver runtime (dlls/ntdll/unix/wine_nt_*.c):
  - real .sys PE load, IAT rebinding, native x64 DriverEntry execution
  - IRP loop, ISR/DPC threads via eventfd
  - Authenticode signature verification (OpenSSL) + two-tier load policy
  - 3-level logging: default silent, -D/--pf full, WINE_NT_QUIET force-off

Kernel module + BT engine (kernel-module/):
  - wine_ko_backend.ko: privileged ops (msr/port/pci/irq) forwarded to kernel
  - BT instruction translation for native NT-kernel execution

See https://github.com/Chimney-Pot-Studio/wine-CPS

%install
mkdir -p %{buildroot}/usr/lib/wine/x86_64-unix
cd %{_sourcedir}/wine-payload
# 保持与 deb 相同的布局 (扁平 .so, loader 在 $dll_dir/)
cp -a usr/lib/wine/x86_64-unix/. %{buildroot}/usr/lib/wine/x86_64-unix/
cp -a usr/lib/wine/x86_64-windows %{buildroot}/usr/lib/wine/ 2>/dev/null || true
cp -a usr/lib/wine/i386-windows   %{buildroot}/usr/lib/wine/ 2>/dev/null || true
cp -a usr/share/wine/ %{buildroot}/usr/share/ 2>/dev/null || true

mkdir -p %{buildroot}/usr/bin
ln -sf /usr/lib/wine/x86_64-unix/wine       %{buildroot}/usr/bin/wine
ln -sf /usr/lib/wine/x86_64-unix/wine       %{buildroot}/usr/bin/wine64
ln -sf /usr/lib/wine/x86_64-unix/wineserver %{buildroot}/usr/bin/wineserver

%files
/usr/lib/wine/x86_64-unix
/usr/lib/wine/x86_64-windows
/usr/lib/wine/i386-windows
/usr/share/fonts
/usr/share/nls
/usr/share/wine.inf
/usr/bin/wine
/usr/bin/wine64
/usr/bin/wineserver

%post
if [ -x /usr/lib/wine/x86_64-unix/wineserver ]; then
  wineserver -k 2>/dev/null || true
fi

%postun
wineserver -k 2>/dev/null || true

%changelog
* Sat Dec 13 2026 CPS Dev <noreply@chimney-pot-studio> - 11.0-20
- Initial RPM build (test release)