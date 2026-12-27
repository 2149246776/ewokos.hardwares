# Apple M4 full desktop profile (self-root RAMFS UI).
# sessiond is already started by init.ramfs.rd for sshd.
@/bin/ipcserv /drivers/fontd
@/bin/ipcserv /drivers/xserverd /dev/x
@/bin/bgrun /sbin/x/xmouse /dev/mouse0
@/bin/bgrun /sbin/x/xmouse /dev/mouse1
@/bin/bgrun /sbin/x/xim_none /dev/keyb0
@/bin/bgrun /sbin/x/xim_none /dev/keyb1
@/bin/bgrun /bin/x/xsession misa
# sleep() takes a 32-bit microsecond delay; 86400s overflows and exits after
# ~505s, which drops init into the rescue shell. Keep each wait below 2^31us.
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
/bin/sleep 3600
