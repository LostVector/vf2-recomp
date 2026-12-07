#!/bin/ash

do_mount() {
    if mount -o rw "${1}"           /tmp/usb; then return 0; fi
    return 1
}

do_root() {
    mkdir -p /boot_root /new_root /overlay_root /sys /proc || return 1
    mount -t proc  -o nodev,noexec,nosuid proc  /proc   || return 1
    mount -t sysfs -o nodev,noexec,nosuid sysfs /sys    || return 1

    mount -t devtmpfs none /dev

    mkdir -p /tmp/usb

    echo "ACM INSTALLATION LOG\n\n" > /tmp/usb/install.log

    fbset -g 480 800 480 1600 32

    fbv -s 1 data/acm_install_s001.png

    sleep 3 # needed for some slow usb keys

    limit=30
    for i in $(seq $limit); do
        if ! do_mount "/dev/sda1"
        then
            echo "Waiting for the root device" >> /tmp/usb/install.log
            sleep 1
        else
            echo "USB root device found... mounting" >> /tmp/usb/install.log
	    fbv -s 1 data/acm_install_s002.png
            break
        fi
        if [[ $i -eq $limit ]];
        then
            echo "No USB found, booting internal" >> /tmp/usb/install.log
	    return 1
        fi
    done

    # Then we backup all the nand partitions
    for i in a b c d e f g; do
	mkdir -p /tmp/usb/backup
	fbv -s 1 data/acm_install_s002.png
	if [[ ! -f /tmp/usb/backup/nand${i}.img ]]; then
		cat /dev/nand${i} > /tmp/usb/backup/nand${i}.img
	fi
    done

    sleep 2
    sync

    # Perform the actual installation
    # nandb (env) already holds the ACM-CFW boot environment; do not write it.
    echo "NAND partition B (env) left unchanged" >> /tmp/usb/install.log

    echo "Looking for updated nandc.img..." >> /tmp/usb/install.log
    if [[ -f /data/nandc.img ]]; then
	echo "Found. Updating NAND partition C (boot)" >> /tmp/usb/install.log
    	cat /data/nandc.img > /dev/nandc
    	sync
    else
	echo "*** ERROR: nandc.img not found!" >> /tmp/usb/install.log
	return 1
    fi

    sleep 2
    sync

    echo "Installation finished, rebooting..." >> /tmp/usb/install.log
    fbv -s 1 data/acm_install_s005.png
    sleep 4
    reboot
}

if ! do_root
then
    echo "ERROR: INSTALLATION FAILED!!!!" >> /tmp/usb/install.log
    fbv -s 1 data/acm_install_s005.png
    /bin/ash
fi
