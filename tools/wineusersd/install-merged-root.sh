#!/bin/bash
# install-merged-root.sh — install the merged-root Wine guard components.
#
# Build wine first (see project README / `make`), then run this as root to
# install the runtime helpers and arrange for the guard daemon to start.
#
# Autostart strategy (best effort, in order):
#   1. systemd (default on most Linux distros, incl. WSL with systemd mode):
#      install wineusersd.service and `systemctl enable` it.
#   2. Non-systemd Linux (no systemd, e.g. some containers / minimal setups):
#      install a one-shot start script and hook it via /etc/rc.local if present,
#      otherwise print manual-start instructions.
#   3. Termux / Android (no systemd, no rc.local): install the start script and
#      instruct the user to launch it from ~/.termux/boot/ (Termux:Boot) or a
#      session. Native fanotify UAC is not available on Termux's kernel; the
#      daemon still hardens dirs and serves the wine-side UAC relax path.
#
# Usage: sudo ./install-merged-root.sh [--wine-src DIR]
set -e

WINE_SRC="${WINE_SRC:-$(cd "$(dirname "$0")/../.." && pwd)}"
WINE_BIN="${WINE_BIN:-$WINE_SRC/wine}"
BIN=/usr/local/bin

echo "Wine source: $WINE_SRC"
echo "Wine binary : $WINE_BIN"

install -m 0755 "$WINE_SRC/tools/wineusersd/target/release/wineusersd"      "$BIN/wineusersd"
install -m 0755 "$WINE_SRC/tools/wineuac/target/release/wineuac"            "$BIN/wineuac"
install -m 0755 "$WINE_SRC/tools/wineusersd/wine-userdel"                   "$BIN/wine-userdel"
install -m 0755 "$WINE_SRC/tools/wineusersd/wine-runas"                      "$BIN/wine-runas"
# Raw-block-device bridge daemon (C, no cargo build needed)
( cd "$WINE_SRC/tools/winediskd" && make ) || { echo "ERROR: winediskd build failed"; exit 1; }
install -m 0755 "$WINE_SRC/tools/winediskd/winediskd"                        "$BIN/winediskd"
# wine-runas needs to know where the wine binary lives
sed -i "s#^WINE_BIN=.*#WINE_BIN=\"$WINE_BIN\"#" "$BIN/wine-runas"
echo "Installed helpers to $BIN"

# Make sure the 'acl' package (setfacl) is present.
if ! command -v setfacl >/dev/null 2>&1; then
    echo "WARNING: setfacl not found. Install the 'acl' package (apt install acl / pkg install acl)."
fi

# --- Autostart ---
if command -v systemctl >/dev/null 2>&1 && [ -d /run/systemd/system ]; then
    echo "systemd detected: enabling wineusersd.service and winediskd.service"
    install -m 0644 "$WINE_SRC/tools/wineusersd/wineusersd.service" /etc/systemd/system/wineusersd.service
    install -m 0644 "$WINE_SRC/tools/winediskd/winediskd.service"  /etc/systemd/system/winediskd.service
    systemctl daemon-reload
    systemctl enable wineusersd
    systemctl start wineusersd || true
    systemctl enable winediskd
    systemctl start winediskd || true
elif [ -f /etc/rc.local ]; then
    echo "No systemd; hooking /etc/rc.local"
    grep -q "$BIN/wineusersd" /etc/rc.local || \
        sed -i "\$a $BIN/wineusersd &\n" /etc/rc.local
    grep -q "$BIN/winediskd" /etc/rc.local || \
        sed -i "\$a $BIN/winediskd &\n" /etc/rc.local
    chmod +x /etc/rc.local
    echo "Added daemon starts to /etc/rc.local (run them now if needed)."
else
    # Termux / other non-systemd: drop a start helper and explain.
    cat >"$BIN/wineusersd-start" <<EOF
#!/bin/bash
# Start the merged-root guard daemon (non-systemd fallback).
rm -f /tmp/.wineusersd.sock
exec $BIN/wineusersd
EOF
    chmod 0755 "$BIN/wineusersd-start"
    cat >"$BIN/winediskd-start" <<EOF
#!/bin/bash
# Start the raw-block-device bridge daemon (non-systemd fallback).
rm -f /tmp/.winediskd.sock
exec $BIN/winediskd
EOF
    chmod 0755 "$BIN/winediskd-start"
    if [ -d "$HOME/.termux/boot" ]; then
        ln -sf "$BIN/wineusersd-start" "$HOME/.termux/boot/wineusersd" 2>/dev/null || true
        ln -sf "$BIN/winediskd-start" "$HOME/.termux/boot/winediskd" 2>/dev/null || true
        echo "Termux:Boot hooks installed."
    fi
    echo "No systemd and no /etc/rc.local. To start the daemons now and at boot:"
    echo "  $BIN/wineusersd-start &"
    echo "  $BIN/winediskd-start &"
    echo "  (Termux: place them in ~/.termux/boot/ via Termux:Boot, or run at session start.)"
fi

echo "Done. Protected dirs: /Program Files, /Program Files (x86), /ProgramData, /windows."
echo "Native-write UAC needs a kernel with fanotify FAN_OPEN_PERM (set"
echo "WINEUSERSD_FANOTIFY_MOUNT=1 to enable mount-mark monitoring on such kernels)."
