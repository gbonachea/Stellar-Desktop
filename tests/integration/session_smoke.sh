#!/usr/bin/env bash
# Starts a throw-away X11 display + D-Bus session and validates the full Stellar
# Desktop session: D-Bus names, window geometry, EWMH properties, rendered
# pixels and graceful logout.
set -euo pipefail

BUILD_DIR="${1:?build directory is required}"
SOURCE_DIR="${2:?source directory is required}"

for tool in xvfb-run dbus-run-session xfwm4 xdotool xwininfo xprop gdbus; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "SKIP: $tool is not installed"
        exit 77
    fi
done

if [ ! -x "$BUILD_DIR/stellar-session" ]; then
    echo "FAIL: stellar-session was not built"
    exit 1
fi

# Run the real probe on a private X server and bus. Its output is buffered in a
# file so that D-Bus activated helper services (portals, accessibility, xfconfd)
# cannot keep the CTest output pipe open after the probe has finished.
#
# HOME/XDG_CONFIG_HOME are redirected *before* dbus-run-session starts so that
# D-Bus activation (dconf in particular) resolves to the throw-away profile and
# never reads or writes the real user configuration.
test_root="$(mktemp -d)"
export STELLAR_TEST_ROOT="$test_root"
export HOME="$test_root/home"
export XDG_CONFIG_HOME="$HOME/.config"
export XDG_DATA_HOME="$HOME/.local/share"
export XDG_CACHE_HOME="$HOME/.cache"
mkdir -p "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CACHE_HOME"

output="$(mktemp)"
status=0
xvfb-run -a -s "-screen 0 1648x928x24 -nolisten tcp" \
    dbus-run-session -- "$SOURCE_DIR/tests/integration/session_probe.sh" \
    "$BUILD_DIR" "$SOURCE_DIR" >"$output" 2>&1 || status=$?
cat "$output"
rm -f "$output"
for _ in 1 2 3 4 5; do
    rm -rf "$test_root" 2>/dev/null && break
    sleep 0.2
done
exit "$status"
