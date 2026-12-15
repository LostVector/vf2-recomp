# Shared allowlist for the dispatcher and supervisor.
overlay_game() {
    case "$1" in
        [Vv][Ff]2) overlay_name=VF2; overlay_rom=vf2.zip ;;
        [Dd][Aa][Yy][Tt][Oo][Nn][Aa]) overlay_name=DAYTONA; overlay_rom=daytona.zip ;;
        *) return 1 ;;
    esac
}

# The codec's ALSA read can return a different number from the last value
# programmed by astromenu. Use the driver's write trace from this menu
# instance, and fall back to the stock volume index in settings.dat.
overlay_menu_gain() {
    local value
    value=$(dmesg | awk -v since="$2" '
        /set vol to [0-9]+$/ {
            stamp=$0
            sub(/^\[[[:space:]]*/, "", stamp)
            sub(/\].*/, "", stamp)
            if (stamp+0 >= since+0) value=$NF
        }
        END {if (value!="") print value}')
    case "$value" in
        0|32|45|55|60|63) printf '%s\n' "$value"; return ;;
    esac
    value=$(sed -n '4{p;q;}' "$1/savedata/settings.dat" 2>/dev/null | tr -d '\r')
    case "$value" in
        0) echo 0 ;; 1) echo 32 ;; 2) echo 45 ;;
        3) echo 55 ;; 4) echo 60 ;; 5) echo 63 ;;
        *) return 1 ;;
    esac
}
