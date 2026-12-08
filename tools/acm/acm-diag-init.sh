#!/bin/ash
# RAM-only ACM-CFW diagnostic init.
#
# This is the stock ACM-CFW /init with three changes:
#   1. it waits up to 30 attempts (1 s each) for /dev/sda1 instead of 5;
#   2. after the stick mounts it remounts it rw briefly and appends a
#      timestamped step log to /boot_root/acm-diag.log;
#   3. it logs the exit status of the overlay and squashfs steps.
# Everything else (squashfs layout, overlayfs, switch_root) is unchanged.
# It writes no NAND partition. A failed USB wait still falls back to /dev/nandd.

export PATH=/bin:/sbin:/usr/bin:/usr/sbin

logdev=
log_ready=0

stamp() {
    read up rest </proc/uptime
    echo "$up"
}

log() {
    [ "$log_ready" = 1 ] || return 0
    echo "[$(stamp)] $*" >>"$logdev" 2>/dev/null
}

do_mount() {
    if mount -o ro "${1}" /boot_root; then return 0; fi
    return 1
}

open_log() {
    mount -o remount,rw /boot_root || return 1
    logdev=/boot_root/acm-diag.log
    log_ready=1
    {
        echo "==== acm-diag start uptime $(stamp) ===="
        echo "mounted /dev/sda1 on attempt $1"
        echo "--- /proc/filesystems ---"
        cat /proc/filesystems
        echo "--- ls -l /dev/sd* ---"
        ls -l /dev/sd* 2>&1
        echo "--- /proc/partitions ---"
        cat /proc/partitions
        echo "--- steps ---"
    } >>"$logdev" 2>/dev/null
    return 0
}

close_log() {
    if [ "$log_ready" = 1 ]; then
        sync
        mount -o remount,ro /boot_root 2>/dev/null
    fi
}

do_root() {
    mkdir -p /boot_root /new_root /overlay_root /sys /proc || return 1
    mount -t proc  -o nodev,noexec,nosuid proc  /proc || return 1
    mount -t sysfs -o nodev,noexec,nosuid sysfs /sys  || return 1
    mount -t devtmpfs none /dev

    limit=30
    i=1
    mounted=0
    while [ "$i" -le "$limit" ]; do
        if do_mount /dev/sda1; then
            mounted=1
            break
        fi
        echo "Waiting for the root device ($i/$limit)"
        sleep 1
        i=$((i + 1))
    done

    if [ "$mounted" != 1 ]; then
        echo "No USB found, booting internal"
        mkdir -p /tmp/nandd
        mount /dev/nandd /tmp/nandd
        mount --move /sys /tmp/nandd/sys
        mount --move /proc /tmp/nandd/proc
        sleep 3
        exec switch_root /tmp/nandd /sbin/init
    fi

    if open_log "$i"; then
        log "USB root mounted at attempt $i"
    fi

    # update the squashfs
    if test -e /boot_root/boot/batocera.update
    then
        mv /boot_root/boot/batocera.update /boot_root/boot/batocera
        log "move batocera.update rc=$?"
        # remove the overlay when updating
        if test -e /boot_root/boot/overlay
        then
            mv /boot_root/boot/overlay /boot_root/boot/overlay.old
            log "move old overlay rc=$?"
        fi
    fi

    # create an overlay on memory
    mount -t tmpfs -o size=256M tmpfs /overlay_root
    tmpfs_rc=$?
    log "tmpfs overlay rc=$tmpfs_rc"
    [ "$tmpfs_rc" -eq 0 ] || { close_log; return 1; }

    mkdir /overlay_root/base /overlay_root/overlay /overlay_root/work /overlay_root/saved
    log "mkdir overlay dirs rc=$?"

    # fill the overlay with the stored one
    if test -f /boot_root/boot/overlay
    then
        if mount -o ro /boot_root/boot/overlay /overlay_root/saved
        then
            cp -pr /overlay_root/saved/* /overlay_root/overlay
            log "copy saved overlay rc=$?"
            umount /overlay_root/saved
            log "umount saved overlay rc=$?"
        else
            log "mount saved overlay failed"
        fi
    fi

    # mount the squashfs
    mount /boot_root/boot/batocera /overlay_root/base
    sq_rc=$?
    log "squashfs mount rc=$sq_rc"
    [ "$sq_rc" -eq 0 ] || { close_log; return 1; }

    # mount the future root in read write
    if ! mount -t overlayfs overlayfs -o rw,lowerdir=/overlay_root/base,upperdir=/overlay_root/overlay /new_root
    then
        # mount only as squashfs, no overlay (xu4 doesn't support overlayfs)
        mount /boot_root/boot/batocera /new_root
        direct_rc=$?
        log "direct squashfs mount rc=$direct_rc"
        [ "$direct_rc" -eq 0 ] || { close_log; return 1; }
    else
        log "overlayfs mount rc=0"
    fi

    close_log

    # moving current mounts
    mount --move /boot_root    /new_root/boot
    move_rc=$?
    if mount -o remount,rw /new_root/boot 2>/dev/null
    then
        echo "[$(stamp)] move /boot rc=$move_rc" >>/new_root/boot/acm-diag.log 2>/dev/null
        mount -o remount,ro /new_root/boot 2>/dev/null
    fi
    [ "$move_rc" -eq 0 ] || return 1

    mount --move /overlay_root /new_root/overlay || return 1
    mount --move /sys          /new_root/sys     || return 1
    mount --move /proc         /new_root/proc    || return 1
    mount --move /dev          /new_root/dev     || return 1

    # switch to the new root
    exec switch_root /new_root /sbin/init || return 1
}

if ! do_root
then
    echo "oooutch !"
    /bin/ash
fi
