#!/bin/ash

# Early-exit variant of acm-init-30.sh (NOT installed yet).
#
# Differences from the installed 30-attempt init:
#   - polls /dev/sda1 once a second for at most 30 seconds, as before;
#   - after the USB bus has settled (USB_SETTLE_SECS, default 10 s) it boots
#     the internal NAND root immediately if no interface with
#     bInterfaceClass 08 (mass storage) is present;
#   - everything else is byte-for-byte the installed init.
#
# USB_SETTLE_SECS is deliberately left as a parameter until the USB timeline
# from the next stick boot confirms how long the bus takes to enumerate.

case "${USB_SETTLE_SECS:-}" in
    ''|*[!0-9]*) USB_SETTLE_SECS=10 ;;
esac

usb_bus_ready() {
    [ -e /sys/bus/usb/devices/usb1 ] || [ -e /sys/bus/usb/devices/usb2 ]
}

usb_mass_storage() {
    for f in /sys/bus/usb/devices/*/bInterfaceClass; do
        [ -f "$f" ] || continue
        [ "$(cat "$f")" = "08" ] && return 0
    done
    return 1
}

boot_internal() {
    echo "No USB found, booting internal"
    mkdir -p /tmp/nandd
    mount /dev/nandd   /tmp/nandd
    mount --move /sys  /tmp/nandd/sys
    mount --move /proc /tmp/nandd/proc
    sleep 3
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

    mount -t devtmpfs none /dev

    for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30; do    
        if ! do_mount "/dev/sda1"
        then
            echo "Waiting for the root device"
            if [ "$i" -ge "$USB_SETTLE_SECS" ] && usb_bus_ready && ! usb_mass_storage
            then
                echo "USB bus settled with no mass-storage interface after $i s"
                boot_internal
            fi
            sleep 1
        else
            echo "USB root device found... mounting"
            break
        fi
        if [[ $i -eq 30 ]];
        then
            echo "No USB found, booting internal"
            mkdir -p /tmp/nandd
            mount /dev/nandd   /tmp/nandd
	    mount --move /sys  /tmp/nandd/sys 
	    mount --move /proc /tmp/nandd/proc
	    sleep 3
            exec switch_root   /tmp/nandd /sbin/init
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
    exec switch_root /new_root /sbin/init || return 1
}

if ! do_root
then
    echo "oooutch !"
    /bin/ash
fi
