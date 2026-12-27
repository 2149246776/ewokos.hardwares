# Wait for wland bring-up + netd DHCP before mounting the NFSv3 client.
/bin/sleep 20
/bin/ipcserv /drivers/nfsfsd /mnt/nfs 192.168.5.161:/Users/tony/work/nfs-llm-test
