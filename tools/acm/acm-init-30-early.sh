#!/bin/ash

# Early-exit nandc init with an optional boot-status screen.
#
# USB wait: polls /dev/sda1 once a second for at most 30 seconds. Once
# /proc/uptime reaches USB_FALLBACK_UPTIME (5 s) it boots the internal NAND root
# immediately if no interface with bInterfaceClass 08 (mass storage) exists.
#
# Boot-status screen: a small static /bootstatus daemon is started as early as
# the framebuffer is available and killed just before either switch_root. It
# draws the USB-found state, the live countdown and the boot target on /dev/fb0.
# The loop only writes /bootstatus.state when the phase changes (wait ->
# disk/usb/stock), so the USB fallback timing is unchanged. If the daemon or
# the framebuffer fails, boot proceeds exactly as without it.
#
# Evidence from the December 7, 2026 NAND boot, with kernel timestamps:
#   2.28 s  internal 4-port hub 1-1 (14cd:8601) appears
#   2.54 s  stick 1-1.2 (05dc:a731) appears, interface 1-1.2:1.0 class 08
#   5.13 s  usb-storage binds (scsi0)
#   6.14 s  /dev/sda1 is ready
#   No other USB devices exist; the cabinet controls are not USB.
# So a stick always shows its class-08 interface well before 5 s. If 5 s pass
# with no such interface, there is no stick; if one exists, keep waiting for
# sda1 up to the 30-attempt limit.

USB_FALLBACK_UPTIME=5

BOOTSTATUS=/bootstatus
BOOTSTATUS_STATE=/bootstatus.state
BOOTSTATUS_PID=
BOOTSTATUS_PHASE=

usb_mass_storage() {
    for f in /sys/bus/usb/devices/*/bInterfaceClass; do
        [ -f "$f" ] || continue
        class=
        read class < "$f" 2>/dev/null
        [ "$class" = "08" ] && return 0
    done
    return 1
}

uptime_seconds() {
    up=0
    read up _ 2>/dev/null </proc/uptime
    echo "${up%%.*}"
}

# The framebuffer screen is optional.  The daemon is started once before the
# USB polling loop and killed just before switch_root; the loop only writes the
# small state file when the phase changes, so the 5 s fallback keeps its timing.
status_set() {
    [ -n "$BOOTSTATUS_PID" ] || return 0
    [ "$1" = "$BOOTSTATUS_PHASE" ] && return 0
    BOOTSTATUS_PHASE=$1
    echo "$1 $2" 2>/dev/null > "$BOOTSTATUS_STATE" || true
}

status_start() {
    [ -x "$BOOTSTATUS" ] || return 0
    [ -n "$BOOTSTATUS_PID" ] && return 0
    # The daemon opens /dev/fb0 itself.  When the kernel has already mounted
    # devtmpfs this succeeds before our own mount below; otherwise the call is
    # a no-op and status_start runs again after the mount.
    [ -e /dev/fb0 ] || return 0
    # Same LCD routing switch as the stock change_output.sh, minus the
    # disptrans-cli scaler call (the framebuffer is set to 480x800 directly).
    # Every write is best effort: the stock rootfs repeats this after
    # switch_root, so a failure here cannot break the stock boot.
    echo 0 2>/dev/null > /sys/class/disp/disp/attr/lcd_para || true
    echo 1 2>/dev/null > /sys/class/lcd/reload_lcd_panel_func || true
    echo 0 2>/dev/null > /sys/class/disp/disp/attr/lcd || true
    echo 1 2>/dev/null > /sys/class/disp/disp/attr/lcd || true
    echo "wait $USB_FALLBACK_UPTIME" 2>/dev/null > "$BOOTSTATUS_STATE" || return 0
    BOOTSTATUS_PHASE=wait
    "$BOOTSTATUS" "$BOOTSTATUS_STATE" >/dev/null 2>&1 &
    BOOTSTATUS_PID=$!
}

status_stop() {
    if [ -n "$BOOTSTATUS_PID" ]
    then
        kill "$BOOTSTATUS_PID" 2>/dev/null
        BOOTSTATUS_PID=
    fi
    return 0
}

boot_internal() {
    echo "No USB found, booting internal"
    if usb_mass_storage
    then
        status_set stock-disk 0
    else
        status_set stock 0
    fi
    mkdir -p /tmp/nandd
    mount /dev/nandd   /tmp/nandd
    mount --move /sys  /tmp/nandd/sys
    mount --move /proc /tmp/nandd/proc
    sleep 3
    status_stop
    exec switch_root   /tmp/nandd /sbin/init
}

do_mount() {
    if mount -o ro "${1}"           /boot_root; then return 0; fi
    return 1
}

do_root() {
    mkdir -p /boot_root /new_root /overlay_root /sys /proc || return 1
    mount -t proc  -o nodev,noexec,nosuid proc  /proc  	|| return 1
    mount -t sysfs -o nodev,noexec,nosuid sysfs /sys 	|| return 1

    # Earliest possible start: if the kernel already mounted devtmpfs, the
    # framebuffer node exists now and the daemon runs before our own devtmpfs
    # mount below.  Otherwise status_start is a no-op here.
    status_start
    mount -t devtmpfs none /dev
    status_start
    loop_start=$(uptime_seconds)

    for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30; do    
        if ! do_mount "/dev/sda1"
        then
            echo "Waiting for the root device"
            found=0
            if usb_mass_storage
            then
                found=1
                status_set disk "$((loop_start + 30))"
            else
                status_set wait "$USB_FALLBACK_UPTIME"
            fi
            if [ "$(uptime_seconds)" -ge "$USB_FALLBACK_UPTIME" ] && [ "$found" -eq 0 ]
            then
                echo "No mass-storage interface by uptime ${USB_FALLBACK_UPTIME}s, booting internal"
                boot_internal
            fi
            sleep 1
        else
            echo "USB root device found... mounting"
            status_set usb 0
            break
        fi
        if [[ $i -eq 30 ]];
        then
            echo "No USB found, booting internal"
            boot_internal
        fi
    done

    # update the squashfs
    if test -e /boot_root/boot/batocera.update
    then
      mount -o remount,rw /boot_root || return 1
      mv /boot_root/boot/batocera.update /boot_root/boot/batocera || return 1
      # remove the overlay when updating
      if test -e /boot_root/boot/overlay
      then
	  mv /boot_root/boot/overlay /boot_root/boot/overlay.old      || return 1
      fi
      mount -o remount,ro /boot_root || return 1
    fi

    # create an overlay on memory
    mount -t tmpfs -o size=256M tmpfs /overlay_root || return 1
    mkdir /overlay_root/base /overlay_root/overlay /overlay_root/work /overlay_root/saved || return 1

    # fill the overlay with the stored one
    if test -f /boot_root/boot/overlay
    then
	# the mount can fail if the fs was open in write and not correctly closed
	if mount -o ro /boot_root/boot/overlay /overlay_root/saved
	then
	    cp -pr /overlay_root/saved/* /overlay_root/overlay || return 1
	    umount /overlay_root/saved                         || return 1
	fi
    fi

    # mount the squashfs
    mount /boot_root/boot/batocera /overlay_root/base || return 1

    # mount the future root in read write
    if ! mount -t overlayfs overlayfs -o rw,lowerdir=/overlay_root/base,upperdir=/overlay_root/overlay /new_root
    then
	# mount only as squashfs, no overlay (xu4 doesn't support overlayfs)
	mount /boot_root/boot/batocera /new_root || return 1
    fi

    # moving current mounts
    mount --move /boot_root    /new_root/boot    || return 1
    mount --move /overlay_root /new_root/overlay || return 1
    mount --move /sys  	       /new_root/sys  	 || return 1
    mount --move /proc 	       /new_root/proc 	 || return 1
    mount --move /dev  	       /new_root/dev  	 || return 1

    # switch to the new root
    status_stop
    exec switch_root /new_root /sbin/init || return 1
}

if ! do_root
then
    status_stop
    echo "oooutch !"
    /bin/ash
fi
