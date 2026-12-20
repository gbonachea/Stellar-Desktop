#!/usr/bin/env bash
# Verifies the X11/EWMH surface exposed by the supported window managers. The
# Xfwm4 profile is mandatory; Muffin is probed only when it is installed and its
# independent compatibility remains reported honestly.
set -euo pipefail

BUILD_DIR="${1:?build directory is required}"
SOURCE_DIR="${2:?source directory is required}"

for tool in xvfb-run dbus-run-session xprop xdpyinfo; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "SKIP: $tool is not installed"
        exit 77
    fi
done

if ! command -v xfwm4 >/dev/null 2>&1; then
    echo "SKIP: Xfwm4 is not installed"
    exit 77
fi

exec xvfb-run -a -s "-screen 0 1648x928x24 -nolisten tcp" \
    dbus-run-session -- "$SOURCE_DIR/tests/wm/wm_probe.sh" "$BUILD_DIR" "$SOURCE_DIR"
