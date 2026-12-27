# 真机 one-shot 与故障重启守卫（Apple M4 Mac mini）

> 2026-12-20 复盘后的最终方案：**不再使用 GRUB chainloader**——默认 Linux 的 Fedora GRUB
> 镜像没有编译 chain 模块（模块清单中无 chain.mod），`chainloader` 命令不可用，
> 旧方案因此卡在 "Press any key to continue..."（探测程序从未运行）。现改为由
> `EFI/BOOT/BOOTAA64.EFI` 启动调度器（dispatcher）实现 one-shot。

## 1. 结构

ESP（`nvme0n1p4`）布局：

```
/EFI/BOOT/BOOTAA64.EFI      我们的 dispatcher（默认被 U-Boot 加载）
/EFI/BOOT/grubaa64.efi      原始 GRUB（保持不动，dispatcher 启动它）
/EFI/BOOT/grub.cfg          **恢复为原始配置，不做修改**
/EFI/EWOKOS/request         一次性标记：内容恰为 "ewokos\n" 才触发 EwokOS
/EFI/EWOKOS/KERNEL.BIN      EwokOS 内核
/EFI/EWOKOS/INITRAMFS.IMG   EwokOS 启动 ramfs
/EFI/EWOKOS/BOOTAA64.EFI    （可保留为同一 dispatcher/loader，供人工调试）
```

## 2. 行为

- **无 request 或内容不匹配**：dispatcher `LoadImage`（优先 device path，回退内存镜像）
  并 `StartImage` 原始 `/EFI/BOOT/grubaa64.efi`，走 untouched 默认 Linux。
- **request 内容为 `ewokos\n`**：
  1. 先把 request 覆写为 `cleared\n` 并 Flush、重新读取校验不再等于 `ewokos\n`；
     任何一步失败都放弃 one-shot，回落到 GRUB→Linux；
  2. 在 `jump_no_mmu` 关闭 MMU/缓存后、跳转内核前，以物理地址武装 Apple SoC Watchdog WD1（77s 内核守卫；UEFI MMU 未武装前不直接写 SoC MMIO，避免未映射访问）；
  3. 加载 KERNEL.BIN/INITRAMFS.IMG、读内存图/GOP/DTB/runtime、ExitBootServices，
     MMU-off 跳转内核。运行期 `powerd` 仅在 `displayd` 成功 bringup 并写入
     `/tmp/display_ok` 后保活 WD1；黑屏或早期驱动失败时不喂狗，77s 后自动复位。
- 即使 EwokOS 内核挂死：WD1 77s 守卫超时后整机复位 → U-Boot 重新加载 dispatcher →
  request 已是 `cleared` → 启动 GRUB → 默认 Linux。WD1 复位会丢弃 DRAM，因此内核/
  用户态日志不依赖 RAM 保留：运行期间 `m4logd` 把 live scratch 日志经 ANS2 NVMe
  写入 ESP 空闲尾区（`M4LOG1`，LBA 57870580），回 Linux 后读取；`EwokScr/EwokSalv`
  仅用于当轮启动守卫诊断。**一次性属性由 ESP 上的 request 文件持久化保证**
  （已在真实 FAT 镜像上验证落盘）。
- 原始 `grub.cfg` 与默认 Linux 条目完全不改；无 GRUB env 依赖。
- **默认启动 EwokOS（2026-12-27）**：系统启动成功后 `/bin/m4bootarm` 在
  `/tmp/display_ok` 出现后通过 ANS2 NVMe 直接定位 FAT32 ESP（支持 4Kn 与 512B
  逻辑扇区）并把 `/EFI/EWOKOS/request` 回写为 7 字节 `ewokos\n`、回读校验，
  成功后创建 `/tmp/boot_default`。`powerd` 在 `display_ok` 存在且
  `/tmp/boot_default` 存在时持续本地保活 WD1，不再需要远端 watcher；此后每次
  重启都会默认进入 EwokOS。每轮 loader 仍先把 request 清为 `cleared\n`：若该次
  EwokOS 在回写前失败（显示未就绪、内核挂死等），WD1 复位后 request 仍为
  cleared，GRUB 默认 Linux 回退链保持不变；若 EwokOS 已回写后运行期挂死，
  复位后会先重试一次 EwokOS，再次失败则回 Linux。若要主动切回 Linux，在 EwokOS
  内以 root 执行 `/bin/m4bootarm linux`（清 request 并触发 2s WD1 复位），或
  `/bin/m4bootarm clear` 后手动 `/bin/reboot`；待下次在 Linux/macOS 侧写入
  `request=ewokos\n` 启动 EwokOS 成功后，默认启动会再次自动恢复。
- 注意：GRUB 回退分支运行在 UEFI 页表下，不能直接按物理地址读写保留 RAM
  scratch 页（会导致未映射访问挂死、无法再进 Linux）；scratch 物理访问已从
  fallback 路径移除。

## 3. 真机操作步骤（每步需用户明确许可）

1. 只读挂载 ESP，读取事故证据（probe.log/fallback.txt 不会存在——探测未运行），
   从本地备份恢复 4 份原始 grub.cfg（当前配置含失效的 chainloader 菜单项）。
2. **阶段 1（零 EwokOS 风险）**：只把 dispatcher 放到 `/EFI/BOOT/BOOTAA64.EFI`
   （保留 `grubaa64.efi`），不放 request；`sync; reboot`，确认设备正常回到 Linux
   （同时验证 U-Boot 能加载我们的 PE，GRUB 回退链正常）。
3. **阶段 2**：部署 `/EFI/EWOKOS/{KERNEL.BIN,INITRAMFS.IMG,BOOTAA64.EFI}`，
   写入 `/EFI/EWOKOS/request` = `ewokos\n`（恰好 7 字节），`sync; reboot`。
   预期 loader 阶段日志写入 EFI 变量 `EwokLog`，内核/用户态日志由 `m4logd`
   落盘到 NVMe ESP 尾区；displayd 成功后 powerd 保活期间上限 120s，随后或失败时
   WD1 复位回 Linux；request 内容应变为 `cleared\n`。
4. 回 Linux 后按无线网卡 MAC 扫网定位 IP，读取 EFI 变量日志
   （`ls /sys/firmware/efi/efivars | grep -i ewok`）。
5. 若阶段 1 卡死且无网络：停止实验，等待现场恢复（按 Enter/断电重上电）。
