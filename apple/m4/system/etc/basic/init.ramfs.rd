# Apple M4 desktop-net baseline: WiFi + soundd first, then SSH, display/UI + USB-C.
# WiFi bring-up is synchronous before device_run; starting it before usbhostd
# avoids overlapping SMC/SPMI setup with the USB-C PD poll (which is active as
# soon as usbhostd starts, and does more work when a Type-C partner is attached).
@/bin/ipcserv /drivers/timerd
@/bin/ipcserv /drivers/piped /dev/pipe0
@/bin/ipcserv /drivers/ramfsd /tmp
@/bin/ipcserv /drivers/nulld /dev/null
@/bin/ipcserv /drivers/logd -k /dev/log
@/bin/ipcserv /sbin/sessiond
@/bin/ipcserv /drivers/m4/wland /dev/wl0
@/bin/ipcserv /drivers/netd /dev/net0 /dev/wl0
# Mount /dev/sound0 before exposing SSH so early sessions and test scripts
# never race the vdevice mount (m4soundd has no hardware bring-up at start).
@/bin/ipcserv /drivers/m4/m4soundd /dev/sound0
# Apple AVD hardware video decoder (lazy firmware boot on first open).
@/bin/ipcserv /drivers/m4/avdd /dev/avd
@/bin/bgrun /sbin/sshd
# Display + GPU desktop stack.
@/bin/ipcserv /drivers/m4/g2dd /dev/g2d
@/bin/ipcserv /drivers/displaymand
@/bin/ipcserv /drivers/m4/displayd /dev/disp0
# USB host controller + HID input.
@/bin/ipcserv /drivers/m4/usbhostd /dev/usb0
@/bin/ipcserv /drivers/m4/hid_keybd /dev/keyb0 /dev/usb0
@/bin/ipcserv /drivers/m4/hid_moused /dev/mouse0 /dev/usb0
# Built-in BCM4388 PCIe Bluetooth HCI transport + HID consumers.
@/bin/ipcserv /drivers/m4/btd /dev/bt0
@/bin/ipcserv /drivers/m4/hid_moused /dev/mouse1 /dev/bt0 bt
@/bin/ipcserv /drivers/m4/hid_keybd /dev/keyb1 /dev/bt0 bt
@/bin/ipcserv /drivers/m4/powerd /dev/power0
@/bin/bgrun /bin/m4bootarm
# NFSv3 mount waits for DHCP in a detached script so UI start is not blocked.
@/bin/shell /etc/m4-nfs.rd &
