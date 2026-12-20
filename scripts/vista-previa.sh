#!/usr/bin/env bash
# Inicia la compilación local dentro de un servidor X11 anidado.
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
build="$root/build"
size=${1:-1280x720}
if [[ $# -gt 1 || ! $size =~ ^[1-9][0-9]*x[1-9][0-9]*$ ]]; then
    echo "Uso: $0 [ANCHOxALTO] (por ejemplo, 1648x928)" >&2
    exit 2
fi
if [[ -z ${DISPLAY:-} ]] || ! xdpyinfo >/dev/null 2>&1; then
    echo "Abre la vista previa desde una sesión gráfica con X11 o XWayland." >&2
    exit 1
fi
for tool in xfwm4 dbus-run-session xauth mcookie gsettings setsid; do
    command -v "$tool" >/dev/null || { echo "Falta la herramienta: $tool" >&2; exit 1; }
done
if command -v Xephyr >/dev/null; then
    server=(Xephyr)
elif [[ -x "$build/preview-tools/usr/bin/Xephyr" ]]; then
    libs=("$build"/preview-tools/usr/lib/*-linux-gnu*)
    server=(env "LD_LIBRARY_PATH=${libs[0]}${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$build/preview-tools/usr/bin/Xephyr")
else
    echo "Falta Xephyr (paquete xserver-xephyr). No es necesario instalar Stellar." >&2
    exit 1
fi
if [[ ! -f "$build/CMakeCache.txt" ]]; then
    cmake -S "$root" -B "$build"
fi
cmake --build "$build" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-2}"

tmp=$(mktemp -d)
server_pid=''
session_pid=''
cleanup() {
    trap - EXIT INT TERM HUP
    if [[ -n $session_pid ]]; then kill -TERM -- "-$session_pid" 2>/dev/null || :; fi
    if [[ -n $server_pid ]]; then kill "$server_pid" 2>/dev/null || :; fi
    wait || :
    rm -rf -- "$tmp"
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP
touch "$tmp/auth"
cookie=$(mcookie)
# El servidor lee la cookie antes de anunciar el número libre en el descriptor 3.
xauth -f "$tmp/auth" add :0 . "$cookie"
"${server[@]}" -displayfd 3 -auth "$tmp/auth" -nolisten tcp -noreset \
    -screen "$size" -title "Stellar Desktop — Vista previa" 3>"$tmp/display" &
server_pid=$!
for ((i=0; i<200; i++)); do
    if read -r number <"$tmp/display" && [[ $number =~ ^[0-9]+$ ]]; then break; fi
    kill -0 "$server_pid" 2>/dev/null || { echo "Xephyr no pudo abrir la ventana." >&2; exit 1; }
    sleep 0.05
done
[[ ${number:-} =~ ^[0-9]+$ ]] || { echo "Xephyr no anunció un display." >&2; exit 1; }
export DISPLAY=":$number" XAUTHORITY="$tmp/auth"
xauth -f "$XAUTHORITY" add "$DISPLAY" . "$cookie"
export HOME="$tmp/home" XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data"
export XDG_CACHE_HOME="$tmp/cache" XDG_RUNTIME_DIR="$tmp/run" XDG_STATE_HOME="$tmp/state"
mkdir -p -m 700 "$HOME" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_RUNTIME_DIR"
unset WAYLAND_DISPLAY SESSION_MANAGER DBUS_SESSION_BUS_ADDRESS
export GDK_BACKEND=x11 GSETTINGS_BACKEND=dconf GSETTINGS_SCHEMA_DIR="$build/schemas"
export DESKTOP_RESOURCE_DIR="$root/resources" PATH="$build:$PATH"
# No ejecutar el autostart del anfitrión ni enviar acciones de energía a logind.
export DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/no-system-bus"
setsid dbus-run-session -- bash -c '
    gsettings set org.desktop.shell session-autostart false
    exec "$1"
' _ "$build/stellar-session" &
session_pid=$!
echo "Vista previa en $DISPLAY ($size). Cierra la ventana para terminar."
wait -n "$server_pid" "$session_pid"
