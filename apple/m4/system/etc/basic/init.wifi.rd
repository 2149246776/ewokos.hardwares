# Apple M4 WiFi profile: wland + netd (no displayd/powerd; WD1 auto-resets).
@/bin/ipcserv /drivers/timerd
@/bin/ipcserv /drivers/piped /dev/pipe0
@/bin/ipcserv /drivers/ramfsd /tmp
@/bin/ipcserv /drivers/nulld /dev/null
@/bin/ipcserv /drivers/logd -k /dev/log
@/bin/ipcserv /drivers/m4/wland /dev/wl0
@/bin/ipcserv /drivers/netd /dev/net0 /dev/wl0
/bin/sleep 200
