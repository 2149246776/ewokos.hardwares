#!/usr/bin/env python3
"""QEMU virt xHCI + USB HID keyboard end-to-end probe (M4 BSP + usbhostd)."""
import json, os, socket, subprocess, sys, time

ROOT = os.path.dirname(os.path.abspath(__file__))
ESP = os.path.join(ROOT, "qemu", "esp")
LOG = os.path.join(ROOT, "qemu", "usb_test.log")
SOCK = "/tmp/m4_usb_qmp.sock"
FW = os.environ.get("QEMU_EFI_FIRMWARE", "/opt/homebrew/share/qemu/edk2-aarch64-code.fd")

def log_has(needle):
    try:
        return needle in open(LOG, "rb").read()
    except FileNotFoundError:
        return False

def wait_log(needle, timeout):
    end = time.time() + timeout
    while time.time() < end:
        if log_has(needle):
            return True
        time.sleep(0.1)
    return False

def qmp_send(sock, cmd):
    sock.sendall((json.dumps(cmd) + "\r\n").encode())
    buf = b""
    sock.settimeout(2.0)
    try:
        while b"\n" not in buf:
            d = sock.recv(4096)
            if not d:
                break
            buf += d
    except socket.timeout:
        pass
    return buf.decode(errors="ignore")

def main():
    try:
        os.unlink(SOCK)
    except FileNotFoundError:
        pass
    if not os.path.exists(ESP):
        print("QEMU_USB_TEST_FAIL: missing qemu/esp", file=sys.stderr)
        return 1
    stick = "/tmp/m4_usb_stick.img"
    if os.path.exists(stick):
        os.unlink(stick)
    with open(stick, "wb") as f:
        f.truncate(64 * 1024 * 1024)
    subprocess.run(["newfs_msdos", "-F", "32", "-S", "512", "-b", "512",
                    "-c", "1", "-s", "131072", "-v", "M4USB", stick],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run(["hdiutil", "attach", "-nobrowse", stick],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    with open("/Volumes/M4USB/HELLO.TXT", "w") as f:
        f.write("M4USB_OK\n")
    subprocess.run(["hdiutil", "detach", "/Volumes/M4USB"],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    behind_hub = os.environ.get("M4_USB_BEHIND_HUB") == "1"
    usb_devices = ["-device", "qemu-xhci,id=xhci"]
    if behind_hub:
        usb_devices += [
            "-device", "usb-hub,id=hub,bus=xhci.0,port=1",
            "-device", "usb-kbd,id=kbd,bus=xhci.0,port=1.1",
        ]
    else:
        usb_devices += ["-device", "usb-kbd,id=kbd,bus=xhci.0"]
    usb_devices += ["-device", "usb-storage,drive=stick,bus=xhci.0"]
    with open(LOG, "wb", buffering=0) as log:
        p = subprocess.Popen([
            "qemu-system-aarch64", "-M", "virt,gic-version=2", "-cpu", "max",
            "-m", "1024", "-nographic", "-monitor", "none", "-bios", FW,
            "-drive", "if=none,file=fat:rw:%s,format=raw,id=hd0" % ESP,
            "-device", "virtio-blk-pci,drive=hd0",
            "-drive", "if=none,file=%s,format=raw,id=stick" % stick,
        ] + usb_devices + [
            "-qmp", "unix:%s,server=on,wait=off" % SOCK,
        ], stdout=log, stderr=subprocess.STDOUT)
        try:
            if behind_hub:
                if not wait_log(b"usbhostd: hub dev=", 20):
                    print("QEMU_USB_TEST_FAIL: hub not enumerated", file=sys.stderr)
                    return 1
                if not wait_log(b"hub_port=1", 10):
                    print("QEMU_USB_TEST_FAIL: keyboard not attached behind hub",
                          file=sys.stderr)
                    return 1
            if not wait_log(b"usbhostd: register keyboard", 20):
                print("QEMU_USB_TEST_FAIL: keyboard not registered", file=sys.stderr)
                return 1
            if not wait_log(b"bsp_usb: msc ready", 10):
                print("QEMU_USB_TEST_FAIL: usb mass storage not ready", file=sys.stderr)
                return 1
            if not wait_log(b"mscprobe: M4USB_OK", 10):
                print("QEMU_USB_TEST_FAIL: FAT32 file read failed", file=sys.stderr)
                return 1
            time.sleep(1.0)
            s = socket.socket(socket.AF_UNIX)
            s.connect(SOCK)
            s.settimeout(2.0)
            try:
                s.recv(4096)
            except socket.timeout:
                pass
            qmp_send(s, {"execute": "qmp_capabilities"})
            qmp_send(s, {"execute": "human-monitor-command",
                         "arguments": {"command-line": "sendkey a"}})
            got = wait_log(b"kbdprobe: 61", 5)
            if not got:
                qmp_send(s, {"execute": "human-monitor-command",
                             "arguments": {"command-line": "sendkey b"}})
                got = wait_log(b"kbdprobe: 62", 5)
            s.close()
            if not got:
                print("QEMU_USB_TEST_FAIL: no key event reached /dev/keyb0", file=sys.stderr)
                return 1
        finally:
            p.terminate()
            try:
                p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()
    print("QEMU_USB_TEST_PASS")
    return 0

if __name__ == "__main__":
    sys.exit(main())
