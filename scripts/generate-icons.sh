#!/usr/bin/env bash
# Generates the monochrome symbolic icon set shipped with Stellar Desktop.
# Every glyph is drawn in black with alpha; desktop::Icons recolours the alpha
# mask at runtime, so no colour is baked into the assets.
set -euo pipefail
dir="$(cd "$(dirname "$0")/.." && pwd)/resources/icons/symbolic"
mkdir -p "$dir"

emit() {
    local name="$1"; shift
    cat > "$dir/$name.svg" <<EOF
<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="#000000" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round">
$*
</svg>
EOF
}

emit logo '<circle cx="12" cy="12" r="9.2"/><path d="M6.4 15.2 L10 9.4 L13 13.2 L15.2 10.8 L17.8 15.2 Z" fill="#000000" stroke="none"/><circle cx="12" cy="5.6" r="1" fill="#000000" stroke="none"/>'

# --- network ---------------------------------------------------------------
emit wifi-off '<path d="M3 8.8 C8 4.2 16 4.2 21 8.8"/><path d="M6.5 12.2 C9.8 9.4 14.2 9.4 17.5 12.2"/><path d="M9.8 15.5 C11.2 14.4 12.8 14.4 14.2 15.5"/><circle cx="12" cy="18.6" r="1.1" fill="#000000" stroke="none"/><path d="M4.5 3.5 L19.5 20.5"/>'
emit wifi-disconnected '<path d="M3 8.8 C8 4.2 16 4.2 21 8.8"/><path d="M6.5 12.2 C9.8 9.4 14.2 9.4 17.5 12.2"/><path d="M9.8 15.5 C11.2 14.4 12.8 14.4 14.2 15.5"/><circle cx="12" cy="18.6" r="1.1" fill="#000000" stroke="none"/><path d="M15.2 16.4 L19 20.2 M19 16.4 L15.2 20.2" stroke-width="1.4"/>'
emit wifi-low '<path d="M9.8 15.5 C11.2 14.4 12.8 14.4 14.2 15.5"/><circle cx="12" cy="18.6" r="1.2" fill="#000000" stroke="none"/>'
emit wifi-medium '<path d="M6.5 12.2 C9.8 9.4 14.2 9.4 17.5 12.2"/><path d="M9.8 15.5 C11.2 14.4 12.8 14.4 14.2 15.5"/><circle cx="12" cy="18.6" r="1.2" fill="#000000" stroke="none"/>'
emit wifi-high '<path d="M3 8.8 C8 4.2 16 4.2 21 8.8"/><path d="M6.5 12.2 C9.8 9.4 14.2 9.4 17.5 12.2"/><path d="M9.8 15.5 C11.2 14.4 12.8 14.4 14.2 15.5"/><circle cx="12" cy="18.6" r="1.2" fill="#000000" stroke="none"/>'
emit ethernet '<rect x="4.5" y="5" width="15" height="11" rx="2"/><path d="M8 16 L8 19.5 M16 16 L16 19.5"/><path d="M8 9 H10 M12 9 H14 M16 9 H16.1 M8 12 H9.5 M11 12 H13 M14.8 12 H16"/>'
emit network-off '<rect x="4.5" y="5" width="15" height="11" rx="2"/><path d="M8 16 L8 19.5 M16 16 L16 19.5"/><path d="M3.5 2.5 L20.5 21.5"/>'
emit bluetooth '<path d="M8 7 L16 17 L12 20 L12 4 L16 7 L8 17"/>'
emit bluetooth-disabled '<path d="M8 7 L16 17 L12 20 L12 4 L16 7 L8 17"/><path d="M3.5 2.5 L20.5 21.5"/>'
emit network '<circle cx="12" cy="12" r="8.5"/><path d="M3.5 12 H20.5"/><path d="M12 3.5 C15 6.5 15 17.5 12 20.5 C9 17.5 9 6.5 12 3.5 Z"/>'

# --- audio -----------------------------------------------------------------
emit volume-muted '<path d="M4 9.5 H7 L11 6 V18 L7 14.5 H4 Z"/><path d="M15 9.5 L19.5 14.5 M19.5 9.5 L15 14.5"/>'
emit volume-low '<path d="M4 9.5 H7 L11 6 V18 L7 14.5 H4 Z"/><path d="M14.5 10 C15.5 11 15.5 13 14.5 14"/>'
emit volume-medium '<path d="M4 9.5 H7 L11 6 V18 L7 14.5 H4 Z"/><path d="M14.5 10 C15.5 11 15.5 13 14.5 14"/><path d="M17 7.8 C19 9.4 19 14.6 17 16.2"/>'
emit volume-high '<path d="M4 9.5 H7 L11 6 V18 L7 14.5 H4 Z"/><path d="M14.5 10 C15.5 11 15.5 13 14.5 14"/><path d="M17 7.8 C19 9.4 19 14.6 17 16.2"/><path d="M19.2 5.5 C21.8 8.2 21.8 15.8 19.2 18.5"/>'

# --- power -----------------------------------------------------------------
emit battery-empty '<rect x="2.5" y="7" width="17" height="10" rx="2"/><path d="M22 10 V14" stroke-width="2.4"/>'
emit battery-low '<rect x="2.5" y="7" width="17" height="10" rx="2"/><rect x="4.5" y="9" width="3.5" height="6" rx="1" fill="#000000" stroke="none"/><path d="M22 10 V14" stroke-width="2.4"/>'
emit battery-medium '<rect x="2.5" y="7" width="17" height="10" rx="2"/><rect x="4.5" y="9" width="7" height="6" rx="1" fill="#000000" stroke="none"/><path d="M22 10 V14" stroke-width="2.4"/>'
emit battery-high '<rect x="2.5" y="7" width="17" height="10" rx="2"/><rect x="4.5" y="9" width="10.5" height="6" rx="1" fill="#000000" stroke="none"/><path d="M22 10 V14" stroke-width="2.4"/>'
emit battery-full '<rect x="2.5" y="7" width="17" height="10" rx="2"/><rect x="4.5" y="9" width="13" height="6" rx="1" fill="#000000" stroke="none"/><path d="M22 10 V14" stroke-width="2.4"/>'
emit battery-charging '<rect x="2.5" y="7" width="17" height="10" rx="2"/><path d="M11.6 8.2 L8.8 12.4 H11.6 L10.6 15.8 L14 11.2 H11.2 Z" fill="#000000" stroke="none"/><path d="M22 10 V14" stroke-width="2.4"/>'
emit ac-power '<path d="M12 3 V10"/><path d="M6.6 6.2 A8 8 0 1 0 17.4 6.2"/>'
emit power '<path d="M12 3 V10"/><path d="M6.6 6.2 A8 8 0 1 0 17.4 6.2"/>'
emit suspend '<path d="M20 14.5 A8.5 8.5 0 1 1 9.5 4"/><path d="M17 4 L20 7 L17 10"/>'
emit hibernate '<path d="M20 14.5 A8.5 8.5 0 1 1 9.5 4"/><path d="M17 4 L20 7 L17 10"/><path d="M15 13 H19 V17 H15 Z"/>'
emit reboot '<path d="M19.5 12 A7.5 7.5 0 1 1 14 5"/><path d="M14 2.5 V6.5 H18"/>'
emit logout '<path d="M10 4.5 H5.5 A1.5 1.5 0 0 0 4 6 V18 A1.5 1.5 0 0 0 5.5 19.5 H10"/><path d="M9 12 H20"/><path d="M16.5 8.5 L20 12 L16.5 15.5"/>'
emit lock '<rect x="4.5" y="10.5" width="15" height="9.5" rx="2"/><path d="M8 10.5 V7.5 A4 4 0 0 1 16 7.5 V10.5"/><circle cx="12" cy="15" r="1.2" fill="#000000" stroke="none"/>'

# --- shell / dock ----------------------------------------------------------
emit launcher '<rect x="4" y="4" width="5.5" height="5.5" rx="1.2"/><rect x="14.5" y="4" width="5.5" height="5.5" rx="1.2"/><rect x="4" y="14.5" width="5.5" height="5.5" rx="1.2"/><rect x="14.5" y="14.5" width="5.5" height="5.5" rx="1.2"/>'
emit folder '<path d="M3.5 7.5 A1.5 1.5 0 0 1 5 6 H9.5 L11.5 8 H19 A1.5 1.5 0 0 1 20.5 9.5 V17 A1.5 1.5 0 0 1 19 18.5 H5 A1.5 1.5 0 0 1 3.5 17 Z"/>'
emit folder-documents '<path d="M3.5 7.5 A1.5 1.5 0 0 1 5 6 H9.5 L11.5 8 H19 A1.5 1.5 0 0 1 20.5 9.5 V17 A1.5 1.5 0 0 1 19 18.5 H5 A1.5 1.5 0 0 1 3.5 17 Z"/><path d="M8 11 H16 M8 13.5 H16 M8 16 H13"/>'
emit folder-download '<path d="M3.5 7.5 A1.5 1.5 0 0 1 5 6 H9.5 L11.5 8 H19 A1.5 1.5 0 0 1 20.5 9.5 V17 A1.5 1.5 0 0 1 19 18.5 H5 A1.5 1.5 0 0 1 3.5 17 Z"/><path d="M12 10.5 V15.5 M9.8 13.3 L12 15.5 L14.2 13.3"/>'
emit settings '<circle cx="12" cy="12" r="3.2"/><path d="M12 3.2 V5.4 M12 18.6 V20.8 M3.2 12 H5.4 M18.6 12 H20.8 M5.8 5.8 L7.3 7.3 M16.7 16.7 L18.2 18.2 M18.2 5.8 L16.7 7.3 M7.3 16.7 L5.8 18.2"/>'
emit appearance '<path d="M12 3.5 C7.3 3.5 3.5 7.3 3.5 12 C3.5 16.7 7.3 20.5 12 20.5 C13.4 20.5 14 19.7 14 18.8 C14 17.9 13.3 17.3 13.3 16.4 C13.3 15.3 14.2 14.5 15.4 14.5 H17 C19 14.5 20.5 13 20.5 11 C20.5 6.8 16.7 3.5 12 3.5 Z"/><circle cx="8" cy="10" r="1" fill="#000000" stroke="none"/><circle cx="11" cy="7.3" r="1" fill="#000000" stroke="none"/><circle cx="15" cy="8" r="1" fill="#000000" stroke="none"/><circle cx="7.5" cy="14" r="1" fill="#000000" stroke="none"/>'
emit trash-empty '<path d="M4.5 7 H19.5"/><path d="M9.5 7 V4.8 H14.5 V7"/><path d="M6.2 7 L7 20 H17 L17.8 7"/><path d="M10 10.5 V16.5 M14 10.5 V16.5"/>'
emit trash-full '<path d="M4.5 7 H19.5"/><path d="M9.5 7 V4.8 H14.5 V7"/><path d="M6.2 7 L7 20 H17 L17.8 7"/><path d="M9 10 L10.5 12 L9 14 L10.5 16 L9.4 18"/><path d="M15 10 L13.5 12 L15 14 L13.5 16 L14.6 18"/>'
emit search '<circle cx="10.5" cy="10.5" r="6.5"/><path d="M15.2 15.2 L20.5 20.5"/>'
emit close '<path d="M6 6 L18 18 M18 6 L6 18"/>'
emit bell '<path d="M6.5 17 H17.5 C16.3 15.8 16 14.4 16 12 V10 A4 4 0 0 0 8 10 V12 C8 14.4 7.7 15.8 6.5 17 Z"/><path d="M10.5 19.5 A1.6 1.6 0 0 0 13.5 19.5"/>'
emit info '<circle cx="12" cy="12" r="8.5"/><path d="M12 10.5 V16.5"/><circle cx="12" cy="7.5" r="1" fill="#000000" stroke="none"/>'
emit warning '<path d="M12 4 L21 19.5 H3 Z"/><path d="M12 10 V14.5"/><circle cx="12" cy="17" r="0.9" fill="#000000" stroke="none"/>'
emit check '<path d="M4.5 12.5 L9.5 17.5 L19.5 6.5"/>'
emit add '<path d="M12 5 V19 M5 12 H19"/>'
emit remove '<path d="M5 12 H19"/>'
emit chevron-left '<path d="M14.5 5.5 L8 12 L14.5 18.5"/>'
emit chevron-right '<path d="M9.5 5.5 L16 12 L9.5 18.5"/>'
emit chevron-up '<path d="M5.5 14.5 L12 8 L18.5 14.5"/>'
emit chevron-down '<path d="M5.5 9.5 L12 16 L18.5 9.5"/>'
emit star '<path d="M12 3.8 L14.5 9.1 L20.3 9.8 L16 13.9 L17.1 19.6 L12 16.8 L6.9 19.6 L8 13.9 L3.7 9.8 L9.5 9.1 Z"/>'
emit star-filled '<path d="M12 3.8 L14.5 9.1 L20.3 9.8 L16 13.9 L17.1 19.6 L12 16.8 L6.9 19.6 L8 13.9 L3.7 9.8 L9.5 9.1 Z" fill="#000000"/>'
emit display '<rect x="3" y="4.5" width="18" height="12" rx="1.8"/><path d="M9 20 H15 M12 16.5 V20"/>'
emit keyboard '<rect x="2.5" y="6.5" width="19" height="11" rx="2"/><path d="M5.5 9.5 H6 M8.5 9.5 H9 M11.5 9.5 H12 M14.5 9.5 H15 M17.5 9.5 H18 M5.5 12 H6 M8.5 12 H9 M11.5 12 H12 M14.5 12 H15 M17.5 12 H18 M8 14.8 H16"/>'
emit mouse '<rect x="6.5" y="3.5" width="11" height="17" rx="5.5"/><path d="M12 4 V9 M8.5 10 H15.5"/>'
emit defaults '<path d="M4 6.5 H20 M4 12 H20 M4 17.5 H20"/><circle cx="8" cy="6.5" r="1.6" fill="#000000"/><circle cx="15" cy="12" r="1.6" fill="#000000"/><circle cx="10" cy="17.5" r="1.6" fill="#000000"/>'
emit workspaces '<rect x="3.5" y="4.5" width="7.5" height="6.5" rx="1"/><rect x="13" y="4.5" width="7.5" height="6.5" rx="1"/><rect x="3.5" y="13" width="7.5" height="6.5" rx="1"/><rect x="13" y="13" width="7.5" height="6.5" rx="1"/>'
emit clock '<circle cx="12" cy="12" r="8.5"/><path d="M12 7 V12 L15.5 14"/>'
emit calendar '<rect x="3.5" y="5.5" width="17" height="15" rx="2"/><path d="M3.5 10 H20.5 M8 3.5 V7 M16 3.5 V7"/><path d="M7.5 13.5 H9 M11.2 13.5 H12.8 M15 13.5 H16.5 M7.5 17 H9 M11.2 17 H12.8"/>'
emit computer '<rect x="3" y="4.5" width="18" height="12" rx="1.8"/><path d="M8 20 H16 M12 16.5 V20"/><path d="M9 8 H15 M9 11 H13"/>'
emit home '<path d="M4 11 L12 4 L20 11"/><path d="M6 10 V19.5 H18 V10"/><path d="M10 19.5 V14.5 H14 V19.5"/>'
emit documents '<path d="M6 3.5 H14 L18.5 8 V20.5 H6 Z"/><path d="M14 3.5 V8 H18.5"/><path d="M9 12 H15 M9 15 H15 M9 18 H13"/>'
emit downloads '<path d="M12 4 V15"/><path d="M7.5 10.5 L12 15 L16.5 10.5"/><path d="M4.5 18.5 V20.5 H19.5 V18.5"/>'
emit user '<circle cx="12" cy="8" r="4"/><path d="M4.5 20.5 C5.5 16.5 8.5 14.5 12 14.5 C15.5 14.5 18.5 16.5 19.5 20.5"/>'
emit arrow-up '<path d="M12 19 V5 M6 11 L12 5 L18 11"/>'
emit arrow-down '<path d="M12 5 V19 M6 13 L12 19 L18 13"/>'

echo "Generated $(ls "$dir" | wc -l) symbolic icons in $dir"
