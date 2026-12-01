#!/usr/bin/env bash
set -euo pipefail

if [ "$(id -u)" -eq 0 ]; then
    echo "Please run this installer as a regular user (not root)." >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HOME_DIR="${HOME}"

DEST_LV2="${HOME_DIR}/.lv2"
DEST_VST3="${HOME_DIR}/.vst3"
DEST_KITS_PARENT="${HOME_DIR}"

INSTALL_LV2=1
INSTALL_LV2_MULTI=1
INSTALL_VST3=1
INSTALL_VST3_MULTI=1
INSTALL_KITS=1

has_gui() {
    [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] && (command -v zenity >/dev/null 2>&1 || command -v kdialog >/dev/null 2>&1)
}

ask_components_gui() {
    local selected=""
    if command -v zenity >/dev/null 2>&1; then
        selected=$(zenity --list --checklist \
            --title="Drumlabooh Installer" \
            --text="Select components to install:" \
            --column="Install" --column="Component" --column="Description" \
            --separator="|" \
            TRUE "lv2" "Drumlabooh LV2 (~/.lv2)" \
            TRUE "lv2_multi" "Drumlabooh Multi LV2 (~/.lv2)" \
            TRUE "vst3" "Drumlabooh VST3 (~/.vst3)" \
            TRUE "vst3_multi" "Drumlabooh Multi VST3 (~/.vst3)" \
            TRUE "drum_sklad" "Drum kits (drum_sklad)" || true)
    elif command -v kdialog >/dev/null 2>&1; then
        selected=$(kdialog --checklist "Select components to install:" \
            "lv2" "Drumlabooh LV2 (~/.lv2)" on \
            "lv2_multi" "Drumlabooh Multi LV2 (~/.lv2)" on \
            "vst3" "Drumlabooh VST3 (~/.vst3)" on \
            "vst3_multi" "Drumlabooh Multi VST3 (~/.vst3)" on \
            "drum_sklad" "Drum kits (drum_sklad)" on \
            --separate-output 2>/dev/null | tr '\n' '|' || true)
    fi

    [ -z "$selected" ] && { echo "Installation cancelled."; exit 0; }

    INSTALL_LV2=0; INSTALL_LV2_MULTI=0; INSTALL_VST3=0; INSTALL_VST3_MULTI=0; INSTALL_KITS=0
    IFS='|' read -ra items <<< "$selected"
    for item in "${items[@]}"; do
        case "$item" in
            lv2) INSTALL_LV2=1 ;;
            lv2_multi) INSTALL_LV2_MULTI=1 ;;
            vst3) INSTALL_VST3=1 ;;
            vst3_multi) INSTALL_VST3_MULTI=1 ;;
            drum_sklad) INSTALL_KITS=1 ;;
        esac
    done
}

ask_kits_dir_gui() {
    local chosen=""
    if command -v zenity >/dev/null 2>&1; then
        chosen=$(zenity --file-selection --directory \
            --title="Choose parent directory for drum_sklad" \
            --filename="${HOME_DIR}/" || true)
    elif command -v kdialog >/dev/null 2>&1; then
        chosen=$(kdialog --getexistingdirectory "${HOME_DIR}" \
            "Choose parent directory for drum_sklad" 2>/dev/null || true)
    fi
    if [ -n "$chosen" ]; then
        DEST_KITS_PARENT="$chosen"
    fi
}

ask_cli() {
    read -r -p "Install LV2 plugins to ${DEST_LV2}? [Y/n] " ans
    [[ "${ans:-Y}" =~ ^[Nn]$ ]] && { INSTALL_LV2=0; INSTALL_LV2_MULTI=0; }

    read -r -p "Install VST3 plugins to ${DEST_VST3}? [Y/n] " ans
    [[ "${ans:-Y}" =~ ^[Nn]$ ]] && { INSTALL_VST3=0; INSTALL_VST3_MULTI=0; }

    read -r -p "Install drum_sklad? [Y/n] " ans
    [[ "${ans:-Y}" =~ ^[Nn]$ ]] && INSTALL_KITS=0

    if [ "$INSTALL_KITS" -eq 1 ]; then
        read -r -p "Parent directory for drum_sklad [${DEST_KITS_PARENT}]: " p
        [ -n "${p:-}" ] && DEST_KITS_PARENT="$p"
    fi
}

if has_gui; then
    ask_components_gui
    if [ "$INSTALL_KITS" -eq 1 ]; then
        ask_kits_dir_gui
    fi
else
    ask_cli
fi

unpack_zip_into() {
    local zip_file="$1"
    local target_dir="$2"
    [ -f "$zip_file" ] || { echo "Missing archive: $zip_file" >&2; exit 1; }
    mkdir -p "$target_dir"
    unzip -oq "$zip_file" -d "$target_dir"
}

[ "$INSTALL_LV2" -eq 1 ] && unpack_zip_into "$SCRIPT_DIR/archives/drumlabooh.lv2.zip" "$DEST_LV2"
[ "$INSTALL_LV2_MULTI" -eq 1 ] && unpack_zip_into "$SCRIPT_DIR/archives/drumlabooh-multi.lv2.zip" "$DEST_LV2"
[ "$INSTALL_VST3" -eq 1 ] && unpack_zip_into "$SCRIPT_DIR/archives/drumlabooh.vst3.zip" "$DEST_VST3"
[ "$INSTALL_VST3_MULTI" -eq 1 ] && unpack_zip_into "$SCRIPT_DIR/archives/drumlabooh-multi.vst3.zip" "$DEST_VST3"

if [ "$INSTALL_KITS" -eq 1 ]; then
    tmp_kits="$(mktemp -d)"
    trap 'rm -rf "$tmp_kits"' EXIT
    unzip -oq "$SCRIPT_DIR/archives/drum_sklad.zip" -d "$tmp_kits"
    extracted_dir="$(find "$tmp_kits" -mindepth 1 -maxdepth 1 -type d | head -n 1)"
    [ -n "${extracted_dir:-}" ] || { echo "Failed to locate extracted drum_sklad folder" >&2; exit 1; }
    mkdir -p "$DEST_KITS_PARENT/drum_sklad"
    cp -a "$extracted_dir/." "$DEST_KITS_PARENT/drum_sklad/"
fi

MSG="Drumlabooh installation complete."
if has_gui; then
    if command -v zenity >/dev/null 2>&1; then
        zenity --info --title="Drumlabooh Installer" --text="$MSG" || true
    elif command -v kdialog >/dev/null 2>&1; then
        kdialog --msgbox "$MSG" || true
    fi
else
    echo "$MSG"
fi
