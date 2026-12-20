#!/usr/bin/env bash
# Executed inside xvfb-run + dbus-run-session by wm_check.sh.
set -euo pipefail

BUILD_DIR="${1:?build directory is required}"
SOURCE_DIR="${2:?source directory is required}"

TMP_ROOT="$(mktemp -d)"
export HOME="$TMP_ROOT/home"
export XDG_CONFIG_HOME="$HOME/.config"
export XDG_DATA_HOME="$HOME/.local/share"
export XDG_CACHE_HOME="$HOME/.cache"
mkdir -p "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CACHE_HOME"

WM_PID=""
cleanup() {
    if [ -n "$WM_PID" ] && kill -0 "$WM_PID" 2>/dev/null; then
        kill -9 "$WM_PID" 2>/dev/null || true
    fi
    rm -rf "$TMP_ROOT"
}
trap cleanup EXIT

fail() {
    echo "FAIL: $*"
    exit 1
}

wait_for_wm() {
    for _ in $(seq 1 80); do
        if xprop -root _NET_SUPPORTING_WM_CHECK 2>/dev/null | grep -q "window id"; then
            return 0
        fi
        sleep 0.1
    done
    return 1
}

check_backend() {
    local binary="$1" expected_name="$2"
    "$binary" --replace >"$TMP_ROOT/$binary.log" 2>&1 &
    WM_PID=$!
    wait_for_wm || fail "$expected_name did not publish _NET_SUPPORTING_WM_CHECK"
    sleep 0.5

    local check_id
    check_id="$(xprop -root _NET_SUPPORTING_WM_CHECK | sed -n 's/.*window id # \(0x[0-9a-fA-F]*\).*/\1/p')"
    [ -n "$check_id" ] || fail "$expected_name check window is missing"
    local wm_name
    wm_name="$(xprop -id "$check_id" _NET_WM_NAME | sed -n 's/.*= "\(.*\)"/\1/p')"
    [ -n "$wm_name" ] || wm_name="$(xprop -id "$check_id" WM_NAME | sed -n 's/.*= "\(.*\)"/\1/p')"
    case "$wm_name" in
        *"$expected_name"*) ;;
        *) fail "$expected_name reported an unexpected name: $wm_name" ;;
    esac

    local supported
    supported="$(xprop -root _NET_SUPPORTED)"
    for atom in \
        _NET_WM_WINDOW_TYPE_DOCK _NET_WM_STRUT_PARTIAL _NET_WM_STRUT \
        _NET_WM_STATE_STICKY _NET_WM_STATE_SKIP_TASKBAR _NET_WM_STATE_SKIP_PAGER \
        _NET_WM_STATE_ABOVE _NET_WM_STATE_HIDDEN _NET_ACTIVE_WINDOW _NET_CLIENT_LIST \
        _NET_CURRENT_DESKTOP _NET_NUMBER_OF_DESKTOPS; do
        echo "$supported" | grep -q "$atom" || fail "$expected_name does not advertise $atom"
    done
    echo "PASS  $expected_name advertises the required EWMH atoms"

    # Exercise a real managed client and confirm it is tracked by the backend.
    local client=()
    if command -v xterm >/dev/null 2>&1; then
        client=(xterm -geometry 200x100+20+20)
    elif command -v xmessage >/dev/null 2>&1; then
        client=(xmessage -geometry 200x100+20+20 stellar-wm-probe)
    fi
    if [ "${#client[@]}" -gt 0 ]; then
        "${client[@]}" >/dev/null 2>&1 &
        local client_pid=$!
        for _ in $(seq 1 40); do
            if xprop -root _NET_CLIENT_LIST | grep -q "0x"; then
                break
            fi
            sleep 0.1
        done
        if xprop -root _NET_CLIENT_LIST | grep -q "0x"; then
            echo "PASS  $expected_name manages real X11 clients"
        else
            fail "$expected_name did not track a real X11 client"
        fi
        kill -9 "$client_pid" 2>/dev/null || true
    else
        echo "SKIP  no manageable X11 test client available for $expected_name"
    fi

    kill -9 "$WM_PID" 2>/dev/null || true
    WM_PID=""
    sleep 0.4
}

check_backend xfwm4 Xfwm4

if command -v muffin >/dev/null 2>&1; then
    check_backend muffin Muffin
else
    echo "SKIP  Muffin is not installed; independent compatibility stays unverified"
fi

echo "RESULT window manager probe completed"
