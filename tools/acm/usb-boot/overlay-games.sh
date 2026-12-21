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


# The FAT filesystem is shared by both games and mounted read-only while idle.
# Match the game's flock and the bridge init's remount/write/sync/remount order.
overlay_usb_device() {
    awk '$2 == "/mnt/vf2" && $3 == "vfat" { print $1; exit }' /proc/mounts
}

overlay_usb_is_ro() {
    awk '$2 == "/mnt/vf2" && $3 == "vfat" && $4 ~ /(^|,)ro(,|$)/ { found=1 }
         END { exit !found }' /proc/mounts
}

overlay_usb_remount() {
    local mode="$1" device="$2" flags
    flags=$(awk '$2 == "/mnt/vf2" && $3 == "vfat" {
        n=split($4,opts,",")
        for(i=1;i<=n;i++)
            if(opts[i] ~ /^(nosuid|nodev|noexec|sync|dirsync|noatime|nodiratime|relatime|strictatime)$/)
                printf ",%s", opts[i]
        exit
    }' /proc/mounts)
    mount -o "remount,$mode$flags" "$device" /mnt/vf2
}

overlay_usb_restore_ro() {
    local device="$1" attempt synced=0
    overlay_usb_is_ro && return 0
    sync || synced=1
    for attempt in 1 2 3; do
        if overlay_usb_remount ro "$device" && overlay_usb_is_ro; then return "$synced"; fi
    done
    return 1
}

overlay_usb_log() {
    awk -v begin="$1" -v end="$2" -v op="$3" -v rc="$4" \
        'BEGIN { printf "USB_WRITE operation=%s duration_ms=%s rc=%s\n", op, (begin!="" && end!="" ? sprintf("%.0f", (end-begin)*1000) : "unknown"), rc }' >&2
}

overlay_usb_write() (
    # BusyBox ash unwinds function locals before running this subshell's EXIT trap.
    usb_operation=$1
    shift
    usb_device=$(overlay_usb_device)
    [ -n "$usb_device" ] || return 1
    flock -n -x 9 || return 1
    read -r usb_started _ </proc/uptime || usb_started=
    trap 'usb_status=$?; trap "" HUP INT TERM
        overlay_usb_restore_ro "$usb_device" || usb_status=1
        read -r usb_ended _ </proc/uptime || usb_ended=
        overlay_usb_log "$usb_started" "$usb_ended" "$usb_operation" "$usb_status"
        exit "$usb_status"' EXIT
    trap 'exit 143' HUP INT TERM
    overlay_usb_remount rw "$usb_device" || return 1
    overlay_usb_is_ro && return 1
    "$@"
) 9>/tmp/vf2-usb-write.lock

overlay_usb_close_interrupted_write() (
    local device
    device=$(overlay_usb_device)
    [ -n "$device" ] || return 0
    flock -n -x 9 || return 1
    overlay_usb_restore_ro "$device"
) 9>/tmp/vf2-usb-write.lock

# A game can die between publishing the thumbnail and replacing the BIN.
# Recover while no one is running the title or displaying its stock cards.
overlay_recover_slots() {
    local dir="$1" slot
    [ -d "$dir" ] || return 0
    for slot in 0 1; do
        if [ -e "$dir/000$slot.transaction" ] || [ -e "$dir/000$slot.next.bin" ] ||
                [ -e "$dir/000$slot.next.png" ] || [ -e "$dir/000$slot.prev.png" ] ||
                [ -e "$dir/000$slot.old-png" ]; then
            overlay_usb_write recovery overlay_recover_pending_slots "$dir"
            return $?
        fi
    done
}

overlay_recover_pending_slots() {
    local dir="$1" slot stem
    [ -d "$dir" ] || return 0
    for slot in 0 1; do
        stem="$dir/000$slot"
        if [ -e "$stem.transaction" ] && [ -e "$stem.next.bin" ]; then
            if [ -e "$stem.prev.png" ]; then
                mv -f "$stem.prev.png" "$stem.png" || return 1
            elif [ ! -e "$stem.old-png" ]; then
                rm -f "$stem.png" || return 1
            fi
            sync || return 1
        fi
        rm -f "$stem.transaction" || return 1
        sync || return 1
        rm -f "$stem.next.bin" "$stem.next.png" "$stem.prev.png" "$stem.old-png" || return 1
    done
}
