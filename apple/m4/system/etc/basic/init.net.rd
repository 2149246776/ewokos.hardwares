# Apple M4 network profile (tg3 + netd; opt-in via PROFILE=net).
@/bin/ipcserv /drivers/timerd
@/bin/ipcserv /drivers/ramfsd /tmp
@/bin/ipcserv /drivers/logd -k /dev/log
@/bin/ipcserv /drivers/piped /dev/pipe0
@/bin/ipcserv /drivers/nulld /dev/null
@/bin/ipcserv /drivers/m4/net /dev/eth0
@/bin/ipcserv /drivers/netd /dev/net0 /dev/eth0
