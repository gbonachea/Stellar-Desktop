#!/usr/bin/env bash
# Executed inside xvfb-run + dbus-run-session by session_smoke.sh.
set -euo pipefail

BUILD_DIR="${1:?build directory is required}"
SOURCE_DIR="${2:?source directory is required}"

if [ -n "${STELLAR_TEST_ROOT:-}" ]; then
    TMP_ROOT="$STELLAR_TEST_ROOT"
    OWN_ROOT=0
else
    TMP_ROOT="$(mktemp -d)"
    OWN_ROOT=1
fi
export HOME="$TMP_ROOT/home"
export XDG_CONFIG_HOME="$HOME/.config"
export XDG_DATA_HOME="$HOME/.local/share"
export XDG_CACHE_HOME="$HOME/.cache"
export PATH="$BUILD_DIR:$PATH"
export GSETTINGS_SCHEMA_DIR="$BUILD_DIR/schemas"
export DESKTOP_RESOURCE_DIR="$SOURCE_DIR/resources"
unset WAYLAND_DISPLAY || true
export GDK_BACKEND=x11
mkdir -p "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_CACHE_HOME" "$XDG_CONFIG_HOME/autostart"

# XDG autostart probe: the session must launch this after the desktop surfaces.
cat >"$TMP_ROOT/autostart-probe.sh" <<'PROBE'
#!/bin/sh
printf 'ran\n' >"$1"
PROBE
chmod 755 "$TMP_ROOT/autostart-probe.sh"
cat >"$XDG_CONFIG_HOME/autostart/stellar-probe.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Stellar integration probe
Exec=$TMP_ROOT/autostart-probe.sh $TMP_ROOT/autostart-ran
Terminal=false
EOF

SESSION_PID=""
SETTINGS_PID=""

kill_display_processes() {
    local pid command_line env_dump
    for pid in /proc/[0-9]*; do
        [ -r "$pid/environ" ] || continue
        env_dump="$( { tr '\0' '\n' <"$pid/environ"; } 2>/dev/null || true)"
        [ -n "$env_dump" ] || continue
        if echo "$env_dump" | grep -qx "DISPLAY=$DISPLAY"; then
            command_line="$(tr '\0' ' ' <"$pid/cmdline" 2>/dev/null || true)"
            case "$command_line" in
                *stellar-session* | *stellar-shell* | *stellar-panel* | *stellar-dock* | \
                    *stellar-notifications* | *stellar-settings* | *xfwm4* | *xfconfd*)
                    kill -9 "${pid##*/}" 2>/dev/null || true
                    ;;
            esac
        fi
    done
}

cleanup() {
    if [ -n "$SETTINGS_PID" ]; then
        kill -TERM "$SETTINGS_PID" 2>/dev/null || true
    fi
    if [ -n "$SESSION_PID" ]; then
        kill -TERM -- "-$SESSION_PID" 2>/dev/null || true
        sleep 0.5
        kill -KILL -- "-$SESSION_PID" 2>/dev/null || true
    fi
    kill_display_processes
    if [ "$OWN_ROOT" -eq 1 ]; then
        rm -rf "$TMP_ROOT" || true
    fi
}
trap cleanup EXIT

fail() {
    echo "FAIL: $*"
    gdbus call --session --dest org.desktop.Session --object-path /org/desktop/Session \
        --method org.desktop.Session.Logout >/dev/null 2>&1 || true
    sleep 1
    if [ -f "$TMP_ROOT/session.log" ]; then
        echo "--- session log (tail) ---"
        tail -n 60 "$TMP_ROOT/session.log" || true
    fi
    exit 1
}

names() {
    gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
        --method org.freedesktop.DBus.ListNames 2>/dev/null || true
}

theme_probe="$XDG_DATA_HOME/icons/StellarProbe"
mkdir -p "$theme_probe/32x32/places"
cat >"$theme_probe/index.theme" <<'THEME'
[Icon Theme]
Name=Stellar probe
Inherits=Serene
Directories=32x32/places
[32x32/places]
Size=32
Type=Fixed
Context=Places
THEME
serene="$DESKTOP_RESOURCE_DIR/icons/Serene/32x32"
cp "$serene/apps/web-browser.png" "$theme_probe/32x32/places/folder.png"
setsid "$BUILD_DIR/stellar-session" >"$TMP_ROOT/session.log" 2>&1 &
SESSION_PID=$!

ready=0
for _ in $(seq 1 160); do
    listing="$(names)"
    if echo "$listing" | grep -q "org.desktop.Shell" &&
        echo "$listing" | grep -q "org.desktop.Panel" &&
        echo "$listing" | grep -q "org.desktop.Dock" &&
        echo "$listing" | grep -q "org.freedesktop.Notifications"; then
        ready=1
        break
    fi
    if ! kill -0 "$SESSION_PID" 2>/dev/null; then
        fail "the session exited before publishing its D-Bus names"
    fi
    sleep 0.25
done
[ "$ready" -eq 1 ] || fail "session D-Bus services did not appear in time"
echo "PASS  session published Shell, Panel, Dock and Notifications names"

autostart_ran=0
for _ in $(seq 1 40); do
    if [ -f "$TMP_ROOT/autostart-ran" ]; then
        autostart_ran=1
        break
    fi
    sleep 0.25
done
[ "$autostart_ran" -eq 1 ] || fail "the XDG autostart application was not launched"
echo "PASS  XDG autostart applications run after the desktop surfaces"

capabilities="$(gdbus call --session --dest org.freedesktop.Notifications \
    --object-path /org/freedesktop/Notifications \
    --method org.freedesktop.Notifications.GetCapabilities)"
echo "$capabilities" | grep -q "body" || fail "notification capabilities are incomplete: $capabilities"
server_info="$(gdbus call --session --dest org.freedesktop.Notifications \
    --object-path /org/freedesktop/Notifications \
    --method org.freedesktop.Notifications.GetServerInformation)"
echo "$server_info" | grep -q "Stellar Desktop" ||
    fail "notification server information is unexpected: $server_info"
notify_result="$(gdbus call --session --dest org.freedesktop.Notifications \
    --object-path /org/freedesktop/Notifications \
    --method org.freedesktop.Notifications.Notify \
    "stellar-probe" 0 "" "Prueba de integración" "Notificación emitida por las pruebas" \
    "[]" "{}" 5000)" || fail "Notify failed"
echo "$notify_result" | grep -Eq 'uint32 [0-9]+|\([0-9]+' ||
    fail "Notify did not return a notification id: $notify_result"
notify_id="$(echo "$notify_result" | grep -Eo '[0-9]+' | head -n1)"
gdbus call --session --dest org.freedesktop.Notifications \
    --object-path /org/freedesktop/Notifications \
    --method org.freedesktop.Notifications.CloseNotification "$notify_id" >/dev/null ||
    fail "CloseNotification failed"
echo "PASS  notification server exposes the freedesktop.org protocol"

state="$(gdbus call --session --dest org.desktop.Session --object-path /org/desktop/Session \
    --method org.desktop.Session.GetState)"
echo "$state" | grep -q "xfwm4" || fail "the session did not acquire Xfwm4: $state"
echo "PASS  Xfwm4 acquired the window manager selection"

geometry() {
    xwininfo -id "$1" 2>/dev/null | awk '
        /Absolute upper-left X:/ {x=$4}
        /Absolute upper-left Y:/ {y=$4}
        /Width:/ {w=$2}
        /Height:/ {h=$2}
        END {print x, y, w, h}'
}

find_window() {
    local class="$1" want_w="$2" want_h="$3" want_x="$4" want_y="$5"
    local id g
    for id in $(xdotool search --class "$class" 2>/dev/null || true); do
        g="$(geometry "$id")"
        read -r x y w h <<<"$g"
        if [ "${w:-0}" = "$want_w" ] && [ "${h:-0}" = "$want_h" ] &&
            [ "${x:-0}" = "$want_x" ] && [ "${y:-0}" = "$want_y" ]; then
            echo "$id"
            return 0
        fi
    done
    return 1
}

PANEL_ID="$(find_window desktop-panel 1648 48 0 0)" || fail "panel window 1648x48 at (0,0) not found"
DOCK_ID="$(find_window desktop-dock 432 72 608 856)" || fail "dock window 432x72 at (608,856) not found"
SHELL_ID="$(find_window desktop-shell 1648 928 0 0)" || fail "desktop surface 1648x928 at (0,0) not found"
echo "PASS  panel, dock and desktop surface geometry match the reference layout"

xprop -id "$PANEL_ID" _NET_WM_WINDOW_TYPE | grep -q "_NET_WM_WINDOW_TYPE_DOCK" ||
    fail "panel is not a dock-type window"
xprop -id "$DOCK_ID" _NET_WM_WINDOW_TYPE | grep -q "_NET_WM_WINDOW_TYPE_DOCK" ||
    fail "dock is not a dock-type window"
for state_atom in STICKY SKIP_TASKBAR SKIP_PAGER; do
    xprop -id "$PANEL_ID" _NET_WM_STATE | grep -q "_NET_WM_STATE_$state_atom" ||
        fail "panel is missing _NET_WM_STATE_$state_atom"
    xprop -id "$DOCK_ID" _NET_WM_STATE | grep -q "_NET_WM_STATE_$state_atom" ||
        fail "dock is missing _NET_WM_STATE_$state_atom"
done
echo "PASS  panel and dock expose dock type and sticky/skip states"

panel_strut="$(xprop -id "$PANEL_ID" _NET_WM_STRUT_PARTIAL)"
echo "$panel_strut" | grep -q "= 0, 0, 48, 0" || fail "panel strut is not top=48: $panel_strut"
dock_strut="$(xprop -id "$DOCK_ID" _NET_WM_STRUT_PARTIAL)"
echo "$dock_strut" | grep -q "= 0, 0, 0, 72" || fail "dock strut is not bottom=72: $dock_strut"
echo "PASS  EWMH struts reserve 48px at the top and 72px at the bottom"

ctl_status="$("$BUILD_DIR/stellar-ctl" status)"
echo "$ctl_status" | grep -qx "wm-active=xfwm4" ||
    fail "desktop-ctl did not report the active window manager: $ctl_status"
echo "PASS  desktop-ctl reports the active Xfwm4 session"

"$BUILD_DIR/desktop-visual-test" "$TMP_ROOT/stellar-desktop.png" ||
    fail "visual regression checks failed"
[ -s "$TMP_ROOT/stellar-desktop.png" ] || fail "the screenshot was not written"
cp "$TMP_ROOT/stellar-desktop.png" "${STELLAR_SCREENSHOT:-/tmp/stellar-desktop.png}"
echo "PASS  root window rendered and captured"

xdotool mousemove 657 890 click 1
launcher="$(timeout 5 xdotool search --sync --onlyvisible --name '^Lanzador de aplicaciones$' | head -1)" ||
    fail "dock did not open the launcher"
xdotool mousemove 90 240 click 1
for _ in $(seq 1 30); do
    xwininfo -id "$launcher" | grep -q 'Map State: IsViewable' || break
    sleep 0.1
done
if xwininfo -id "$launcher" | grep -q 'Map State: IsViewable'; then
    fail "launcher remained visible after clicking the desktop"
fi
echo "PASS  clicking outside dismisses the launcher"

xdotool mousemove 37 24 click 1
accounts_window="$(timeout 8 xdotool search --sync --onlyvisible --class '^stellar-accounts$' | head -1)" ||
    fail "panel logo did not open the Stellar account manager"
names | grep -q 'org.desktop.Accounts' || fail "native account manager did not register"
xdotool windowactivate --sync "$accounts_window"
xdotool key alt+F4
echo "PASS  panel logo opens the standalone Stellar account manager"

for pair in '1462 Conexiones' '1500 Sonido' '1545 Energía' '134 Calendario'; do
    read -r button title <<< "$pair"
    xdotool mousemove "$button" 24 click 1
    popup="$(timeout 4 xdotool search --sync --onlyvisible --name "^${title}$" | head -1)" ||
        fail "the $title indicator did not open"
    read -r px py pw ph <<< "$(geometry "$popup")"
    (( py == 48 && px >= 0 && px + pw <= 1648 && ph > 60 && py + ph <= 928 )) ||
        fail "$title outside usable screen: $px $py $pw $ph"
    xdotool mousemove 720 630 click 1
    for _ in $(seq 1 30); do
        xdotool search --onlyvisible --name "^${title}$" >/dev/null || break
        sleep 0.05
    done
    if xdotool search --onlyvisible --name "^${title}$" >/dev/null; then
        fail "$title stayed open after click on desktop"
    fi
done
echo "PASS  indicator windows open below the panel and dismiss on outside clicks"

for theme in StellarProbe Serene; do
    gsettings set org.desktop.shell icon-theme "$theme"
    expected="$serene/places/folder.png"
    if [ "$theme" = StellarProbe ]; then expected="$theme_probe/32x32/places/folder.png"; fi
    matched=""
    for _ in $(seq 1 30); do
        if "$BUILD_DIR/desktop-visual-test" --dock-folder "$expected" >/dev/null; then
            matched=yes
            break
        fi
        sleep 0.1
    done
    [ -n "$matched" ] || fail "dock did not render the folder supplied by $theme"
done
echo "PASS  dock switches between a user icon theme and bundled Serene"

"$BUILD_DIR/stellar-settings" >"$TMP_ROOT/settings.log" 2>&1 &
SETTINGS_PID=$!
settings_window=""
for _ in $(seq 1 60); do
    for id in $(xdotool search --class desktop-settings 2>/dev/null || true); do
        read -r _sx _sy sw sh <<<"$(geometry "$id")"
        if [ "${sw:-0}" = "900" ] && [ "${sh:-0}" = "600" ]; then
            settings_window="$id"
            break
        fi
    done
    [ -n "$settings_window" ] && break
    kill -0 "$SETTINGS_PID" 2>/dev/null || fail "desktop-settings exited before mapping its window"
    sleep 0.2
done
[ -n "$settings_window" ] || fail "Settings Center window 900x600 was not found"
echo "PASS  Settings Center opens a 900x600 window"
check_dock_toggle() {
    local xid="$1" x="$2" state
    sleep 0.5
    for state in Iconic Normal; do
        xdotool mousemove "$x" 889 click 1
        for _ in $(seq 1 40); do
            xprop -id "$xid" WM_STATE | grep -q "window state: $state" && break
            sleep 0.05
        done
        xprop -id "$xid" WM_STATE | grep -q "window state: $state" ||
            fail "dock click did not change window $xid to $state: $(xprop -id "$xid" WM_CLASS WM_STATE)"
    done
}
check_dock_toggle "$settings_window" 806
if command -v xmessage >/dev/null; then
    xmessage -name stellar-dock-probe -title stellar-dock-probe "Dock probe" &
    probe_pid=$!
    probe_window="$(timeout 5 xdotool search --sync --onlyvisible --name '^stellar-dock-probe$' | head -1)"
    xdotool windowactivate --sync "$settings_window"
    check_dock_toggle "$probe_window" 885
    kill "$probe_pid"
    wait "$probe_pid" || true
fi
xdotool mousemove 4 140
kill -TERM "$SETTINGS_PID" 2>/dev/null || true
wait "$SETTINGS_PID" 2>/dev/null || true
SETTINGS_PID=""

gsettings set org.desktop.shell desktop-show-icons true
for panel_height in 48 80; do
    gsettings set org.desktop.shell panel-height "$panel_height"
    found=""
    for _ in $(seq 1 30); do
        if find_window desktop-panel 1648 "$panel_height" 0 0 >/dev/null &&
           "$BUILD_DIR/desktop-visual-test" --icon-inset "$TMP_ROOT/stellar-desktop.png" "$panel_height" >/dev/null; then
            found=yes
            break
        fi
        sleep 0.1
    done
    [ -n "$found" ] || fail "desktop icons do not respect the ${panel_height}px panel"
done
echo "PASS  desktop icons start below the panel and follow live height changes"

gdbus call --session --dest org.desktop.Session --object-path /org/desktop/Session \
    --method org.desktop.Session.Logout >/dev/null
for _ in $(seq 1 80); do
    if ! kill -0 "$SESSION_PID" 2>/dev/null; then
        SESSION_PID=""
        echo "PASS  session logged out gracefully"
        exit 0
    fi
    sleep 0.25
done
fail "the session did not exit after Logout"
