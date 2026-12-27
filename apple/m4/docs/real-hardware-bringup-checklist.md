# 真机 bringup 操作清单（需用户许可后执行）

> 每次执行前逐项打勾；未获用户许可，不得做任何可能让设备卡死/失联的操作。
> 全部写入/重启/危险操作（GRUB 改动、部署载荷、重启、看门狗/MMIO 试验）都需要用户明确许可。

## 0. 前置状态确认（只读）

- [ ] 按无线 MAC `d0:11:e5:7e:b3:22` 扫 `192.168.5.0/24` 定位当前 IP（DHCP 可能变化）。
- [ ] SSH root 可达、`uptime` 正常；确认 `/proc/device-tree/model` 为 `Apple Mac mini (M4, 2024)`。
- [ ] `modprobe vfat` 后只读挂载 `/dev/nvme0n1p4`，读取并保存：
  - `/mnt/efi/EFI/EWOKOS/probe.log`、`fallback.txt`（2026-12-20 事故证据）
  - `/mnt/efi/grub/ewokos.env`（确认 `next_entry` 状态）
  - 4 份 `grub.cfg` 当前内容（确认是否仍是带隐患的版本）
  - EFI 变量：`ls /sys/firmware/efi/efivars | grep -i ewok`

## 1. 恢复原始 GRUB 配置（需许可）

> 2026-12-20 03:34 恢复后只读取证（SSH 192.168.5.183，uptime 0）：
> - 4 份 grub.cfg 已是原始版本 md5 `1bc26b98ae274d1ac9bc7f8845fbcdd2`；
> - `/EFI/BOOT/BOOTAA64.EFI` 与 `/EFI/BOOT/grubaa64.efi` 同为原始 GRUB 2.12
>   md5 `35480665178ab32897f06bc1a1bad70b`；
> - 仍遗留旧探测程序 `/EFI/EWOKOS/BOOTAA64.EFI`（无 request、无 EwokLog 变量）；
> - `/grub/ewokos.env` 仍含 `next_entry=ewokos`（当前 grub.cfg 不再加载它）。
> 按用户“暂不操作真机”，以上遗留项尚未清理，等待后续明确许可。

- [ ] 根因已确认：182 的 GRUB 镜像没有 chain 模块，原 chainloader 菜单项会卡在
      "Press any key to continue..."（探测程序从未运行）。
- [ ] 从备份 `/Users/tony/work/macos/apple-m4-backup/esp-before-20261220.tar`
      恢复 4 份原始 `grub.cfg`；删除/清空 `/grub/ewokos.env` 的 `next_entry`。
- [ ] 不改 UEFI BootOrder、不改默认 Linux 条目、不改原始 `grubaa64.efi`。

## 2. 阶段 1：验证 dispatcher + GRUB 回退（零 EwokOS 风险，需许可）

> 2026-12-20 20:01-20:05 已完成（用户批准）：备份 `/tmp/esp-pre-stage1.tar`；清理旧
> `/EFI/EWOKOS/BOOTAA64.EFI`、清空 `ewokos.env next_entry`；部署 dispatcher
> （md5 `5dbee2043c035feae48eee931adc04b0`）为 `/EFI/BOOT/BOOTAA64.EFI`；`sync; reboot` 后
> 机器自动回到 Linux（新 IP 192.168.5.184），原始 grubaa64.efi/grub.cfg 保持不变。

- [x] 将本机 `efi/BOOTAA64.EFI`（dispatcher）部署为 `/EFI/BOOT/BOOTAA64.EFI`，
      **不创建** `/EFI/EWOKOS/request`；确认 `/EFI/BOOT/grubaa64.efi` 为原始 GRUB。
- [ ] `sync; reboot`，等待正常回到 Linux（验证 U-Boot 能加载我们的 PE，且 dispatcher
      能成功启动原始 GRUB/默认 Linux）。若卡死：停止实验，等现场恢复。

## 3. 阶段 2：内核真机首次 one-shot（需用户逐次许可）

- [ ] 部署 `EFI/EWOKOS/{KERNEL.BIN,INITRAMFS.IMG,BOOTAA64.EFI}`（UP 真机核），校验 sha256。
- [ ] 写入 `/EFI/EWOKOS/request` 内容恰为 `ewokos\n`（7 字节），`sync`，回读校验。
- [ ] 确认守卫链：dispatcher 先覆盖 request 为 `cleared\n` 并验证落盘 → 关闭 MMU 后
      以物理地址武装 WD1 → 跳转内核；内核不喂狗 → 最迟 77s WD1 复位 → request 已 cleared → GRUB → Linux。
- [ ] `sync; reboot`，等待自动回到 Linux（可能换 IP）。
- [ ] 只读取证：
  - [ ] SSH 回来、uptime 重置；`/EFI/EWOKOS/request` 内容为 `cleared`；
  - [ ] 读 `/sys/firmware/efi/efivars/EwokLog-*`（strings）；
  - [ ] 若卡死超过 3 分钟且无网络：停止后续实验，等现场恢复，记录失败现象。

## 3. 首次内核验证目标（按日志顺序）

- [ ] `=== ewokos booting ===` 出现在帧缓冲/EFI 变量日志
- [ ] `kernel: load kernel config ... [OK]`
- [ ] `arch_show_config` 显示 `Apple Mac mini (M4, 2024)`、16GB 级别内存
- [ ] `kernel: init kernel event ... [OK]`
- [ ] `kernel: loading init ... [ok]`（ramfs 可读）
- [ ] init/core/vfsd/sdfsd klog 出现（rootfs=self）

## 4. 后续阶段（逐次许可）

- ramfs 自检：默认 `init.ramfs.rd` 启动 ttyd/logd/powerd/displayd/usbhostd/hid；
  `/bin/m4probe` 与 `/bin/hwprobe` 已打进镜像，可按需选择 `PROFILE=net`、
  `HWPROBE=1` 或手工运行 `/bin/m4probe` 采集日志（日志经 SYS_KPRINT 进帧缓冲/EwokLog）。
- 随后 network（tg3 只读探测 → DART → 驱动）与其他驱动。
