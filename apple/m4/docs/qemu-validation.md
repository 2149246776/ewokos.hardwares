# QEMU virt 离线验证（Apple M4 移植）

真机操作必须获得用户许可；在真机恢复/许可之前，用 QEMU virt 上的同一套
loader + kernel + ramfs 代码做端到端回归。

## 变体差异（`APPLE_M4_QEMU_TEST`）

| 项 | Apple M4 真机 | QEMU virt 变体 |
|---|---|---|
| 内存基址 | `0x10001384000`（>1TiB） | `0x40000000`，`-m 1024` |
| kernel 物理地址 | `0x10011384000` | `0x48080000` |
| early window | `0x10010000000` (64MB) | `0x48000000` (64MB) |
| 中断控制器 | AICv3 (FIQ timer + AIC IRQ) | 共享 GICv2（PPI27 timer） |
| 控制台 | simple-framebuffer + UEFI 变量日志 | PL011 `0x09000000` |
| 看门狗 | WD1 守卫 | 不编程（fatal 用 UEFI ResetSystem） |
| CPU | Apple M4 P/E cores | `-cpu max`（必须支持 16K granule；`cortex-a72` 不支持会 level1 translation fault） |

## 运行

```bash
make -C hardwares/apple/m4/system          # 共享 basic + 最小 libbsp -> system/build_aarch64
make -C hardwares/apple/m4/kernel          # 真机 10 核 SMP 内核 -> kernel/kernel.bin（SMP=no 为 UP）
make -C hardwares/apple/m4/kernel TEST_QEMU=1   # QEMU 内核 -> kernel/kernel_qemu.bin
make -C hardwares/apple/m4/efi bundle      # BOOTAA64.EFI + KERNEL.BIN + INITRAMFS.IMG
make -C hardwares/apple/m4/efi qemu-run    # EDK2 + vvfat ESP + virtio-blk，串口输出
make -C hardwares/apple/m4/efi qemu-test   # 10s 超时自动断言（QEMU_TEST_PASS）
make -C hardwares/apple/m4/efi qemu-grub-fallback GRUB_EFI=/path/grubaa64.efi  # 无 request 时回到真实 GRUB
make -C hardwares/apple/m4/efi qemu-guard-test GRUB_EFI=/path/grubaa64.efi     # 畸形 request（缺换行/多余字节/大小写）回退 GRUB
make -C hardwares/apple/m4/efi PROFILE=net qemu-net-test   # virtio-net + netd + DHCP（QEMU_NET_TEST_PASS）
```

`bsp_eth.c` 在运行时按 `sys_info.mmio.size`（QEMU 32MB 窗口）选择 QEMU 专用的
`bsp_eth_virtio.c` 轮询 virtio-net 后端；真机仍走 tg3+DART，两者共用 `drivers/m4/net`、
netd 与 `init.net.rd`。2026-12-20 实测 QEMU virtio-net 启动日志输出
`virtio-net: ready mac=52:54:00:12:34:56 q=64`，随后 netd DHCP 成功：
`DHCP IP: 10.0.2.15`、`DHCP GATEWAY: 10.0.2.2`（logd `-k` 转发到串口）。

`qemu-run` 使用 `/opt/homebrew/share/qemu/edk2-aarch64-code.fd`、`-M virt,gic-version=2,
-cpu max -m 1024`，FAT 目录 `efi/qemu/esp`（vvfat）作为 ESP。

## 已验证结果（2026-12-20）

EDK2 自动加载 `EFI\BOOT\BOOTAA64.EFI` → loader 打印 kernel/initramfs 大小、EBS，
跳转 MMU-off 入口；内核串口输出：

```
=== ewokos booting ===
kernel: init kernel malloc     ... [OK]
kernel: init sd                ... [OK]     (loader ramdisk ext3 reader)
kernel: load kernel config     ... [OK]
kernel: remapping kernel mem   ... [OK]
  machine              Apple Mac mini (M4, 2024)
  arch                 aarch64-16k
  ...
kernel: init kernel event      ... [OK]
kernel: loading init ... [ok]
sdfsd: main argc=3 arg1=-b
sdfsd: ext3_probe ret=3 / ext3_init ret=0
sdfsd: mount published
m4probe: machine=[Apple Mac mini (M4, 2024)] arch=[aarch64] cores=1 page=16384
m4probe: usable=1024 MB mmio=16 MB sys_dma=889 MB pid=17
m4probe: fb=32@0x0 0x0 pitch=0 fmt=0 rd=16777216@0x7b68c000 flags=0x1 src=1
m4probe: ok
init: rootfs=self; keeping boot RAMFS, switchroot skipped
init: starting rescue shell
init: /drivers/m4/uartd /dev/tty0 [failed]!   (console driver 尚未实现，预期)
```

### Dispatcher + 真实 GRUB 镜像验证（2026-12-20）

用 182 备份的真实 Fedora GRUB（`esp-before-20261220.tar` 的 grubaa64.efi）在 QEMU：
- 无 `/EFI/EWOKOS/request`：dispatcher 通过 device-path `LoadImage` 成功启动 GRUB，
  出现 GRUB 2.12 菜单；
- 写入 `request="ewokos\n"`：dispatcher 消费并改写为 `cleared`，启动 QEMU 内核跑到
  `m4probe: ok`；在真实 FAT32 镜像（`/tmp/fat.img`）上确认 `request` 持久变为 `cleared`；
- 同时确认旧方案失败原因：该 GRUB 镜像内嵌 100 个模块中没有 `chain.mod`，执行
  `chainloader` 会报 `can't find command 'chainloader'` 并停在 `Press any key`。

QEMU 专属 profile（`make -C hardwares/apple/m4/efi PROFILE=qemu qemu-run`）还会启动
`drivers/m4/ttyd`（PL011 串口 tty，IRQ 33）与 `sessiond/session`，实测出现
`[/dev/tty0] login:` 提示、输入回显和密码掩码（RX 中断路径工作）；该驱动在真机检测到
framebuffer 存在会主动退出，不影响真机 profile。

这验证了：PE loader 加载/文件读取/bootinfo/内存图/ExitBootServices、16K 页表与
boot.S 入口、bootinfo/内存图解析与 kalloc_arch、内核 VM 初始化、PL011 控制台、
CNTV + GICv2 定时器/调度、ramfs ext3 读取、`/sbin/init`→core/vfsd/sdfsd 启动流程，
以及用户态 `/bin/m4probe` 经 SYS_KPRINT 把 sys_info/platform_data 写回内核控制台。
PL011 用户态 tty 进一步验证了外设 IRQ 到用户进程的派发、VFS 设备节点与登录会话壳。
Apple 专属 AICv3/FIQ、simple-framebuffer 控制台、EFI 变量日志仍需真机（获许可后）验证。

### USB xHCI/HID 离线回归（2026-12-21）

新增 QEMU virt 上的 PCI xHCI + `usb-kbd` 测试路径：M4 `bsp_usb.c` 检测到
mmio 窗口为 QEMU 32MB 时扫描 ECAM 上的 `0c:03:30` xHCI，映射 BAR0 后复用
同一份轮询 `xhci.c`/`usbhostd`/`hid_keybd` 枚举链路；DMA 走 identity 映射
（真机仍走双 DART）。命令：

```bash
make -C hardwares/apple/m4/efi PROFILE=qemu qemu-usb-test
```

已观测到 `bsp_usb: qemu xhci at 00:03.0`、`xhci0: v1.00 ports=8`、
`usbhostd: hid endpoint type=keyboard`、`usbhostd: register keyboard`，
断言 `QEMU_USB_TEST_PASS`。`qemu-usb-test` 现在由 `qemu_usb_test.py` 驱动：除断言键盘注册外，还通过
QMP `human-monitor-command sendkey` 注入按键并断言 `m4kbdprobe` 从
`/dev/keyb0` 读到 `kbdprobe: 61/62`，验证完整 QEMU usb-kbd → xHCI →
usbhostd → hid_keybd → `/dev/keyb0` 输入链路。测试同时挂载一个 `usb-storage`
设备并断言 `bsp_usb: msc ready`（日志可见 `usbhostd: msc claimed` 以及
`usbfat32fsd` 被拉起），验证 Bulk-Only Transport 的 INQUIRY/READ CAPACITY
路径。测试脚本会生成带 `HELLO.TXT` 的 FAT32 镜像并由 `/bin/m4mscprobe`
从 `/mnt/udisk0/HELLO.TXT` 读出，日志出现 `mscprobe: M4USB_OK`，覆盖到
FAT32 挂载与文件读取；真机仍待目标机恢复后验证。

新增 `PROFILE=qemu qemu-usb-hub-test`：`qemu_usb_test.py` 改为可选把键盘放到
QEMU `usb-hub` 端口 1 下（`M4_USB_BEHIND_HUB=1`），断言 `usbhostd: hub dev=`、
`hub_port=1`、键盘注册与按键事件，验证 xHCI route string/多级枚举与
`usbhostd` hub 分支；QEMU `usb-hub` 本身为 full-speed，因此真机 Apple HS
USB2 Hub 下 full-speed 键盘的 TT/Split 路径仍需上板验证（字段布局已按
Linux xHCI `slot_ctx->tt_info = hub slot_id | ttport<<8` 对照）。


### 2026-12-21 回归（离线修正后）

NVMe/GPIO/DART/SPMI 离线修正后重新构建并回归：
`make -C hardwares/apple/m4/efi PROFILE=qemu qemu-test` →
`QEMU_TEST_PASS`；`PROFILE=qemu qemu-usb-test` → `QEMU_USB_TEST_PASS`；
`PROFILE=net qemu-net-test` → `QEMU_NET_TEST_PASS`。
随后重新执行默认 `make bundle` 恢复真机 initramfs profile。
真机仍离线，尚未做本轮上板验证。

追加审计修复（2026-12-21）：NVMe 拆分 reg[9] NVMe 与 reg[3] NVMMU 基址并
在 `CSTS.RDY` 等待中轮询 RTKit；DART 激活改为 Linux 的全局
`ENABLE_STREAMS` 语义；xHCI DMA pool 64KB 对齐改按物理地址；tg3
`GRC_LOCAL_CTRL` 补 GPIO_UART_SEL。随后进一步修正 RTKit deadline 残留
（DCP 初始化完成后清除、SMC 初始化后清除且每条命令重设 5s）、非相干
tg3/USB DART leaf PTE 设置 `NO_CACHE`、GPIO pull 跳过 LOCK 引脚；重新构建后
三项 QEMU 回归全部通过，默认硬件 bundle 已更新。

追加 4Kn/线性队列修正（2026-12-21）：`bsp_nvme.c` 的 `ANS_LINEAR_SQ_CTRL`
改为 RMW 置 EN；根据真机 GPT `sector_size=4096` 取证，公共 `sdfsd.c` 的 NVMe
探测/读写改为按设备 LBA 与字节区间访问（兼容 1024/2048/4096 字节 ext3 块，
详见 `shared-code-changes.md`）。重新构建后 `qemu-test`、`qemu-usb-test`、
`qemu-usb-hub-test`（新增）均通过。

2026-12-22 最终回归（tg3/console/init 修复后）：`qemu-test`、`qemu-usb-test`、
`qemu-usb-hub-test`、`qemu-net-test`、`qemu-grub-fallback`、`qemu-guard-test`
全部 PASS（GRUB 来自 `/Users/tony/work/macos/apple-m4-backup/esp-before-20261220.tar`），
随后重建默认硬件 bundle 并同步回目标机。

追加 QEMU 变体守卫（2026-12-22）：为默认 profile 增加 `m4probe` 输出，并在
`powerd`（SPMI PMU/SMC 只读探测）与 `m4logd`（ANS2 NVMe 初始化）中加入与
`displayd` 相同的平台数据判定（`platform_data.fb.phy_base == 0` 视为 QEMU 变体）。
此前默认 profile 在 QEMU 下会因访问真机物理地址触发 data abort，修复后重新构建并回归：
`qemu-test`、`PROFILE=qemu qemu-usb-test`、`PROFILE=qemu qemu-usb-hub-test`、
`PROFILE=net qemu-net-test` 全部 PASS；随后重建默认硬件 bundle 恢复真机 profile。


2026-12-27 tg3 环回修复后回归：先用 `make -C hardwares/apple/m4/kernel TEST_QEMU=1`
重建 `kernel_qemu.bin`（此前缓存内核包含旧页表池限制，QEMU 启动报
`allocable page-table pool exhausted`），随后 `PROFILE=net qemu-net-test`
通过（`QEMU_NET_TEST_PASS`：virtio-net ready、DHCP IP/GATEWAY 正常）。
QEMU 构建会以 PROFILE=net 重写本地 `efi/INITRAMFS.IMG`，测后已用最终桌面
干净镜像恢复（MD5 `e64fb9dea7a6874f3b0af4712e1a02db`）。
