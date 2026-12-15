# Shared allowlist for the dispatcher and supervisor.
overlay_game() {
    case "$1" in
        [Vv][Ff]2) overlay_name=VF2; overlay_rom=vf2.zip ;;
        [Dd][Aa][Yy][Tt][Oo][Nn][Aa]) overlay_name=DAYTONA; overlay_rom=daytona.zip ;;
        *) return 1 ;;
    esac
}

# Read and restore the live stock mixer. The menu owns its saved settings.
overlay_gain() {
    value=$(/usr/bin/amixer -D hw:1 cget "name=Lineout volume control" 2>/dev/null |
        sed -n 's/^[[:space:]]*:[[:space:]]*values=//p')
    case "$value" in
        ""|*[!0-9,]*) return 1 ;;
    esac
    printf '%s\n' "$value"
}

overlay_set_gain() {
    case "$1" in
        ""|*[!0-9,]*) return 1 ;;
    esac
    /usr/bin/amixer -q -D hw:1 cset "name=Lineout volume control" "$1" &&
        [ "$(overlay_gain)" = "$1" ]
}
