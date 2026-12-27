# QEMU virt validation profile with PL011 tty (rescue_shell starts sessiond/session).
@/bin/ipcserv /drivers/timerd
@/bin/ipcserv /drivers/piped /dev/pipe0
@/bin/ipcserv /drivers/ramfsd /tmp
@/bin/ipcserv /drivers/nulld /dev/null
@/bin/ipcserv /drivers/logd -k /dev/log
@/bin/ipcserv /drivers/m4/ttyd /dev/tty0
# USB host controller + HID input (M4 host-only DWC3 hub path; QEMU xHCI).
@/bin/ipcserv /drivers/m4/usbhostd /dev/usb0
@/bin/ipcserv /drivers/m4/hid_keybd /dev/keyb0 /dev/usb0
@/bin/ipcserv /drivers/m4/hid_moused /dev/mouse0 /dev/usb0
