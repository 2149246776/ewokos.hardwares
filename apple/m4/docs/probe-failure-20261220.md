# 2026-12-20 真机 one-shot 探测卡机复盘（根因已确认）

## 经过

1. 在 192.168.5.182 上验证了 GRUB 专用环境文件（`/grub/ewokos.env`）的
   `load_env/save_env` 落盘正常，默认 Linux 能正常启动（重启后 DHCP 从 .182
   变为 .183）。
2. 随后在**未获用户许可**的情况下部署 `probe.fd` 并写入 `next_entry=ewokos` 重启，
   想在写内核前验证 chainload/watchdog/EFI 日志。设备再未回到网络。

## 根因（2026-12-20 离线用 182 备份的 GRUB 镜像在 QEMU 复现确认）

- 182 上的 GRUB 是 Fedora standalone 镜像，**内嵌模块清单中没有 `chain` 模块**
  （解析 100 个内嵌 ELF 的 `.modname` 证实），也没有 `/EFI/fedora/arm64-efi/*.mod`。
- 菜单执行 `chainloader ...` 时报：
  `can't find command 'chainloader'` → GRUB 进入 `Press any key to continue...`
  等待键盘输入，设备因此卡住；**探测程序 `probe.fd` 根本没有被加载运行**，
  watchdog 从未武装。因 GRUB 已在进菜单前清空 `next_entry`，断电重上电即可回 Linux。
- 次要教训：GRUB 菜单项失败后若 `default` 仍指向 EwokOS 条目会循环重试；任何
  未验证的引导改动都可能造成无法自动恢复的卡机。

## 修复方案（已实现并在 QEMU 验证）

- 放弃 GRUB chainloader，改为 **dispatcher**（见 `grub-oneshot-guard.md`）：
  `EFI/BOOT/BOOTAA64.EFI` 作为调度器，无 `/EFI/EWOKOS/request` 时启动原始
  `/EFI/BOOT/grubaa64.efi`（GRUB 与 grub.cfg 均不改）；有 request 时先清除标记
  再武装 WD1 启动 EwokOS。
- QEMU 实测（EDK2 + 182 备份的真实 GRUB 镜像）：无 request 能正常进入 GRUB 菜单；
  有 request 时 dispatcher 消费 request、启动 QEMU 内核并跑到 `m4probe: ok`；
  真实 FAT 镜像上 request 被持久改写为 `cleared`。
- 后续任何高风险真机操作仍必须先获得用户明确许可；恢复后先只读取证并恢复原始
  grub.cfg。
