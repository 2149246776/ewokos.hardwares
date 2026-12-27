# Apple M4 Mac mini（Mac16,10 / J773g / T8132）移植目录

参考 `hardwares/qcom/8gen3/` 的组织方式，将 EwokOS 移植到 Apple M4 Mac mini。
硬件信息、寄存器/地址、引导链与安全调试纪律见 `docs/`：

- [`docs/apple-m4-hardware.md`](docs/apple-m4-hardware.md)：2026-12-20 实机采集的
  DT / iomem / interrupts / PCI / watchdog / framebuffer / 固件与分区基线。
- [`docs/grub-oneshot-guard.md`](docs/grub-oneshot-guard.md)：GRUB one-shot 与故障重启守卫规范。
- [`docs/probe-failure-20261220.md`](docs/probe-failure-20261220.md)：一次未获许可的预验证
  one-shot 导致设备卡住的复盘与后续流程修正。
- [`docs/shared-code-changes.md`](docs/shared-code-changes.md)：本移植涉及的公共/架构层改动
  清单与原因（提交前需用户批准）。
- [`docs/qemu-validation.md`](docs/qemu-validation.md)：QEMU virt 变体（`APPLE_M4_QEMU_TEST`）
  离线全链路验证方法与 2026-12-20 结果。
- [`docs/network-plan.md`](docs/network-plan.md)：阶段 3 网络路线与 tg3/brcmfmac/DART 资料整理。
- [`docs/other-driver-plan.md`](docs/other-driver-plan.md)：阶段 4 显示/DCP、USB、NVMe/SMC 路线与 powerd 说明。
- [`docs/audio-usb-c.md`](docs/audio-usb-c.md)：CS42L84/SN012776 音频 codec、AOP/ADMAC、`m4soundd` 与 SN201202X USB-C PD/DP 驱动进展。

## 目录结构

```text
docs/       硬件基线、守卫规范、复盘与公共改动审批清单
include/    平台共享头文件 apple_m4_platform.h（bootinfo / 平台数据 / 物理地址常量）
efi/        UEFI loader 与安全探测程序：
              main.c -> BOOTAA64.EFI（读 \EFI\EWOKOS\KERNEL.BIN + INITRAMFS.IMG）
              probe.c -> probe.fd（守卫验证用，未经许可不再上真机）
kernel/     EwokOS 内核（真机默认 10 核 SMP，可 SMP=no 构建 UP）：config.mk / make.bsp / mkos.lds.S / bsp/*
              bsp/start.c         早期页表（identity + high alias + MMIO/FB 窗口）
              bsp/hw_info_arch.c  bootinfo、UEFI 内存图、kalloc_arch、arch_vm
              bsp/uart.c          真机 console/调试日志输出已关闭（QEMU 保留 PL011）
              bsp/aic.c / irq.c   AICv3 外部 IRQ + FIQ 向量转发（arch timer）
              bsp/timer.c         CNTV 系统 tick
              bsp/sd.c            内核 ramdisk ext3 读取钩子（仅内存只读）
system/     ramfs 构建与 Apple 平台 BSP（libbsp、ttyd/displayd/usbhostd/powerd/net 等）
```

## 构建

工具链：`aarch64-none-elf-gcc`（PATH 内，同 8gen3）。

```bash
# 内核（真机默认 10 核 SMP，产物 kernel/kernel.bin / kernel.elf；
# 单核调试可用 make -C hardwares/apple/m4/kernel SMP=no -> kernel_up.bin）
make -C hardwares/apple/m4/kernel

# EFI loader -> efi/BOOTAA64.EFI（读取 \EFI\EWOKOS\KERNEL.BIN + INITRAMFS.IMG）
make -C hardwares/apple/m4/efi

# 安全探测程序 -> efi/probe.fd（仅离线/QEMU 验证用）
make -C hardwares/apple/m4/efi probe

# 系统（最小 ramfs：共享 system/basic + 本机 libbsp）
make -C hardwares/apple/m4/system

# QEMU virt 离线全链路验证（EDK2 -> loader -> kernel -> ramfs -> init）
# USB xHCI + HID 键盘 / USB MSC FAT32 端到端验证
make -C hardwares/apple/m4/efi PROFILE=qemu qemu-usb-test
make -C hardwares/apple/m4/kernel TEST_QEMU=1
make -C hardwares/apple/m4/efi qemu
make -C hardwares/apple/m4/efi qemu-run
# 自动回归（捕获 10s 串口日志并断言关键里程碑）
make -C hardwares/apple/m4/efi qemu-test
# QEMU 变体下 powerd 等通过平台数据 fb.phy_base==0 跳过真机 MMIO 探测
# 带 PL011 tty + login 会话的 QEMU profile
make -C hardwares/apple/m4/efi PROFILE=qemu qemu-run
# 网络 bringup profile（tg3 + netd；真机运行前需用户许可）
make -C hardwares/apple/m4/efi PROFILE=net bundle
# QEMU virtio-net 网络栈端到端回归（DHCP）
make -C hardwares/apple/m4/efi PROFILE=net qemu-net-test
```

## 真机 GPU 应用测试流程

### 1. 安全守卫（必须先做）

- 本地 watcher：`/tmp/m4_watch.sh` 每 5s 通过 EwokOS SSH 执行 `/bin/wdping` 刷新
  `powerd` 的 WD1；one-shot 阶段（`/tmp/boot_default` 尚未生成）watcher 停止时
  77s 后 WD1 自动复位回 Linux。默认启动模式生效后 `/bin/m4bootarm` 会回写
  `request=ewokos\n` 并创建 `/tmp/boot_default`，`powerd` 在 `display_ok` 后本地
  持续保活 WD1，无需依赖远端 watcher；内核/驱动真正挂死仍会停喂狗并复位回退。
- 只通过 ESP `/EFI/EWOKOS/request` 内容 `ewokos\n` 做 EwokOS 启动；loader 每轮先清为
  `cleared\n`。displayd 成功且 `/bin/m4bootarm` 回写校验通过后，下一次默认仍进
  EwokOS；失败或未回写时自动回 GRUB→Linux。**不要修改 GRUB 配置或关闭 WD1 守卫。**
- 从 EwokOS 切回 Linux：EwokOS 内执行 `/bin/m4bootarm linux`（root），它会将 ESP
  request 清为 `cleared\n` 并武装 2s WD1 复位，重启后由 GRUB 进入默认 Linux；
  也可以 `/bin/m4bootarm clear` 后自行 `/bin/reboot`。切回 EwokOS 需在 Linux/macOS
  挂载 ESP 执行 `printf 'ewokos\n' > /EFI/EWOKOS/request` 后重启，成功后再次自动
  恢复 EwokOS 默认启动。
- 高风险操作（重新部署镜像、真机重启、Power 管理）需在用户许可下执行。

### 2. 构建并部署镜像

```bash
# 板级系统 + 桌面 profile initramfs
make -C hardwares/apple/m4/system
make -C hardwares/apple/m4/efi bundle PROFILE=desktop
# 仓库内 /etc/wlan/network.json 为空模板；重新执行过 system 构建后
# build_aarch64 下的副本也会被重置为空配置。WiFi 凭据不入库，部署前注入：
e2cp -p -O 0 -G 0 /tmp/m4-network.json \
    hardwares/apple/m4/efi/INITRAMFS.IMG:/etc/wlan/network.json
md5 hardwares/apple/m4/efi/INITRAMFS.IMG hardwares/apple/m4/efi/KERNEL.BIN
```

在 EwokOS 内执行 `/bin/reboot` 回到 Linux，随后从 Linux 写入 ESP 并触发一次 one-shot：

```bash
IP=<M4-IP>
# Linux 侧使用本机已配置的 SSH 密钥；EwokOS 侧使用 root SSH 登录
scp -o IdentitiesOnly=yes -i <ssh-key> \
    hardwares/apple/m4/efi/INITRAMFS.IMG \
    hardwares/apple/m4/efi/KERNEL.BIN root@$IP:/tmp/

/tmp/m4ssh $IP '
  mount /dev/nvme0n1p4 /mnt/esp
  cp /tmp/INITRAMFS.IMG /mnt/esp/EFI/EWOKOS/INITRAMFS.IMG
  cp /tmp/KERNEL.BIN /mnt/esp/EFI/EWOKOS/KERNEL.BIN
  printf "ewokos\n" > /mnt/esp/EFI/EWOKOS/request
  sync; umount /mnt/esp; reboot
'
```

等待 EwokOS 启动完成（`/bin/uname -a` 返回 `Ewok micro-kernel OS, Apple Mac mini (M4, 2024)`）。

### 3. 现场启动 GPU 应用（ocean / teapot / xfinder）

桌面 initramfs 已将 `ocean` 与 `teapot` 打包到 `/apps/opengl/{ocean,teapot}`
（含 `res/icon.png`，可由 xapps 应用列表发现），不再依赖 NFS 拷贝：

```bash
# EwokOS SSH（root）；先确认桌面自动 cube 是否占用，需要时停掉
# /bin/kill <桌面 cube 的 PID>
/bin/bgrun /apps/opengl/ocean/ocean
/bin/bgrun /apps/opengl/teapot/teapot
# xfinder 大窗口验证（确认 xwm/xserverd 持续响应，不触发合成器卡死）
/bin/bgrun /apps/xfinder/xfinder
```

启动后用 `/bin/ps`、`/bin/devcmd /dev/x/list` 与 `/bin/devcmd /dev/x/bufs` 确认
应用与 `g2dd`/`xserverd`/`xwm/misa` 均保持响应；`xwm_themes/misa` 的
`frame_blur=0` 快路径跳过大窗口逐像素背景扫描，修复 xfinder 打开时合成器卡死。
测试结束或切换负载前，停掉测试进程并确认桌面输入仍正常。

### 4. 诊断/性能测试开关

- `/home/root/pgl_direct`：启用 EGL direct present（省掉 ws_g 二次拷贝）；桌面镜像已默认固化该标志。
- `/home/root/pgl_prof`：EGL 侧 profile，5s 输出到 `/home/root/eglprof.txt`。
- `/apps/pglprof`：portablegl 引擎 profile（输出到 stdout）。
- 2D 回归：`/bin/m4avtest g2dfill`（opaque fill/clean 与 `graphclean alpha0` 透明 raw clean）、`g2dscale`/`g2dsa`/`g2drot`/`g2dtri`/`g2dblur` 应全部 `bad=0`。

## 当前进度（2026-12-28）

| 阶段 | 状态 |
|---|---|
| 硬件取证与目录骨架 | 完成（M4 Mac mini / J773g / T8132，真机 Linux 现场） |
| GRUB one-shot 机制 | 已改为 EFI dispatcher + request 一次性标记 + WD1 77s 守卫；QEMU fallback/guard 已验证；真机多轮 guarded one-shot 自动回 Linux；`/bin/m4bootarm` 在桌面就绪后回写 `request=ewokos\n` 并由 `powerd` 本地保活，默认启动 EwokOS，支持 `/bin/m4bootarm linux` 安全切回 Linux |
| 调试日志 | 已清理：帧缓冲 console、scratch 标记/日志、`m4logd` NVMe 日志与 UEFI `EwokLog/EwokScr/EwokMap` 变量均已移除 |
| kernel | 真机启动修复（`arch_boot_entry` 处理 P-core MPIDR 0x10100）后进入 init；QEMU 全链路通过。**10 核 SMP 真机通过**：loader v4 从运行时 DT 提取 10 个 CPU 的 MPIDR/`cpu-release-addr`；`arch_boot_entry`/`arch_core_id` 按 E0–E5 + P0–P3 映射逻辑核；m1n1 spin-table 唤醒全部副核（stage 1–7 完成，10/10 active）；AP 先建立 idle 当前任务再 arm CNTV、TVAL 先写后使能 CNTV、晚期开 IRQ；AP 空闲用 WFE 并由 core0 1 kHz FIQ 广播 `sev` 唤醒（绕开 M4 副核 WFI 不醒的问题；保留 P0 WFI）；`SMP=yes` 为真机默认构建，`SMP=no` 保留 UP 变体（10 核 SMP 验证镜像：KERNEL.BIN MD5 `ef331d3273dd1234b826b19bd00ca9af`，INITRAMFS.IMG MD5 `3627593bf0335a4646ac55dfb8519743`） |
| ramfs | 最小 ramfs + init/core/vfsd/sdfsd + ttyd/displayd/usbhostd 等在真机启动；rootfs=self |
| network | **WiFi BCM4388 真机通过**：`drivers/m4/wland` 完成 SMC 上电、DART 19-stream 映射、固件/CLM/TXCAP 下载、msgbuf/dcmd/event、扫描/WPA2 关联、flow ring 收发与 netd DHCP（动态地址）；tg3 真机 PHY loopback 自发自收通过：`/bin/m4avtest eth` 完成 1514B TX/RX DMA 帧校验（`tx=1/1 rx=0->1 ... got=1514/ok`，公共 `bsp_eth_write/poll/read` 连续 4 帧校验 `api_frames=4/4`），`ethinit` 无载波 5s 返回；修复 DART 全 stream 映射、HOSTCC 合并参数、单队列 RX_MODE 与 send engine mode，接线后待复测 link/DHCP |
| other driver | 真机已验证 NVMe ANS2，displayd DCP/RTKit 真机 HDMI 与 Type-C DP 均通过：Back-right（`dcpext0/ATC3`, crossbar state 2）驱动原生 **5120x2160@60**（EDID 模式 flags=0x08，非合成标准模式），0x3840000 DMA framebuffer、HBR3 8100 Mb/s、mode/surface 成功，桌面已启用 M4 专属 HiDPI（`/etc/x/x.json`: `hidpi=1, hidpi_scale=2.0`；状态栏 5120x40、xlauncher 640x128、窗口边框 2x，抓屏确认合成正常），`/bin/wavplayer`/`mp3player`/`oggplayer` 与桌面运行正常；Back-left 路由（`dcpext1/ATC1`, state 4）已实现。SMC RTKit init/write + 传感器、SPMI PMU、powerd reboot/WD1 与 SYS_PLATFORM_CTL reset 正常；`devcmd /dev/power0 sensors` 只读 SMC 查询真机通过（IEEE754 raw 解码：TH0x≈22°C、TW0P≈20°C、F0Ac 1001rpm / F0Mx 4900rpm、PSTR≈5854mW、VD0R 12590mV、ID0R 465mA；powerd 启动保留 SMC 句柄）；10 核 SMP 下 AOP/AVD 固件+DART/audio/PD/usbc/acio 探针回归全部通过；USB DWC3 xHCI 4 控制器（front ATC2 + rear ATC0/1/3）均就绪，DP 占用的 ATC3/ATC1 走 USB2-only host，根端口 1/2 Apple USB2/3 Hub `05ac:800b/800c` `enumerate_ok`；`/tmp/usb_state` 记录控制器/端口状态。HID/MSC 与 USB2 DP-port 外设需现场设备验证，SMC shutdown 需现场按键恢复。**NVMe 零拷贝/SG 真机通过**：`bsp_nvme` 实现 `read_phys`/`write_phys`/`read_sg`（PRP1/PRP2/PRP-list，4 KiB 页，单命令最多 2049 页，支持跨 8 MiB 自动分块），`bsp_nvme_caps()=PHYS|SG (0x3)`；`/bin/m4avtest nvme` 在真机校验 1/2/3/16/240 块 cached DMA 零拷贝读写、虚拟 bounce 路径和三段散列 `read_sg` 全部通过；`sdfsd` RA 缓冲/ scatter 与 `devcmd` 客户端零拷贝路径补齐 cache clean/invalidate，4 KiB 对齐外请求自动回退普通缓冲；ANS2 Identify 真机实测 `APSTA=0/NPSS=0`（仅 PS0，无 APST/额外睡眠状态），驱动已实现 APST 检测/关闭回读及 `bsp_sdfsd_cmd apst` 报告接口，真机报告 `apst=unsupported apsta=0 npss=0 sleep=PS-1`；新增 `bsp_nvme_shutdown()`（Flush → CC.SHN → CSTS.SHST 轮询 → disable CC.EN/等待 RDY=0）：ANS2 实测不报告 SHST（始终 0），Flush 后控制器 disable 成功（`last_csts=0`），`/bin/m4avtest nvmeshutdown` rc=0，随后整机复位回 Linux 正常启动；NVMe SMART/Health 日志读取真机通过（`crit=0x00`、温度 19.85°C、磨损 4%、可用备用 100%、通电 958h、异常掉电 319、media_err=0、err_log=0），`bsp_sdfsd_cmd smart` 与 `m4avtest nvme` 输出完整；**AVD VP9 硬件解码真机通过**：`system/bin/avd_vp9.inc` 解析 VP9 头/概率并复用 legacy open-fw 指令流，`/bin/m4avtest vp9` 对 320x240 48 帧硬件输出与 FFmpeg 软件解码逐字节一致（MD5 `577ae0a310964ba575732610d257b23b`），VideoPlayer 接入 `/dev/avd` codec 3 播放 WebM 测得 `video_backend=avd`、`video_frames=48`；最终干净桌面镜像 `INITRAMFS.IMG` MD5 `e64fb9dea7a6874f3b0af4712e1a02db`（部署注入 WiFi 配置后为 `09d28ad5c00be3f1bfaaf31507bafe97`）、`KERNEL.BIN` MD5 `ef331d3273dd1234b826b19bd00ca9af`；`ipcserv` ready 预算调为 20s，修复 5K DP 慢协商时 displayd 被 8s 误杀的桌面启动问题 |
| Bluetooth | **真机通过（HCI/控制器）**：`bsp_bt.c` 在 M4 上启动 BCM4388 BT function（`14e4:5f72`）固件、RTI/context、9+6 rings、HCI event/ACL 路径；从 macOS FactoryData 提取的 15040B BTBF 校准与 PTB 固定分片通过；共享 WiFi/BT Port0 DART 由 `bsp_m4_dart_shared.c` 用 SysV SHM 页表协调（修复 AArch64 NOCACHE SHM 上 `ldaxr/stxr` data abort）。桌面 `btd /dev/bt0` + `hid_moused/keybd ... bt` + 双鼠标/键盘 X 输入正常，`devcmd /dev/bt0 state` 为 `powered=1 ready=1 le_supported=1`；LE/classic 扫描切片交替正常。Magic Mouse 尚未进入配对广播态（需现场唤醒/按键），待配对后验证 HID 输入 |
| audio / codec / speaker | **真机通过**：`bsp_i2c` PASemi + `bsp_cs42l84`（devid 42a84、插拔/耳麦检测、48/96k PLL、DAC -20dB、capture/ADC）+ `bsp_tas2764`（SN012776 quirks、BOP/DC/gain/DVC、故障锁存清除/自动恢复）+ `bsp_aop`/`bsp_admac`（RTKit v12、MCA 48k/96k、ADMAC TX0/2、RX2）。`m4soundd` `/dev/sound0` 支持 PCM 8–192k、16/24/32-bit、播放/捕获、线性重采样、`check_poll_events` + `VFS_EVT_WR/RD` 阻塞唤醒（1 MiB ring 长流稳定）。真机验证 48k/44.1k 1.5s、96k `cout` 1.5s、`mic 48000 16 1` 40960 B/429 ms、`wavplayer`/`mp3player`/`oggplayer` 及 `m4avtest audio`（faults=00 clear=0）全部通过；TAS2764 已对齐 Linux I2S IB_IF 极性/250-BCLK/mute-ramp 时序，CS42L84 对齐 Linux HP_VOL_CTL/slot 路由/插拔检测，共享 MCA 速率在 route 切换前自动恢复，高采样率 capture 输出缓冲按需 flush、32-bit 捕获无 UB，`/tmp/m4soundd.volume` 可选 0-100 实时音量测试钩子（变化日志），播放期耳机热插拔自动切路由（模拟验证 spkr↔cout），AOP 跨进程 owner 锁 `/tmp/aop.lock`（magic/pid/uuid/booted，含同进程/半写锁保护）防重复 RTKit/DART，所有 codec/amp/ADMAC/AOP 打开错误均清理并触发 m4soundd fallback；真实耳机/耳麦/麦克风听感待现场验证；**DisplayPort 音频已实现**：`displayd` 启动 SIO（protocol 10，42-bit 4 级 DART）并绑定 `dcpext0` 的 `dcpav-audio-interface`，`m4soundd` 通过 `/tmp/m4soundd.route=dp` 把 `48k/16bit/2ch` PCM 经 `/dev/disp0` dev_cntl 推送至 SIO 通道 0x66 与 DCP AV 链路；真机 1s PCM 实测 34 REPORT / 24 数据周期 / 192096 B，5s 长流实测 127 REPORT / 118 数据周期 / 960128 B（镜像 MD5 `591a8c307d6f083c347776844442b372`），DP 与 spkr 路由切换回归通过，待现场听感确认；**AVD H.264/H.265 硬件解码已真机通过**：实现 `/dev/avd` 驱动（`drivers/m4avdd`，懒启动 AVD 固件/42-bit DART/VP-PP FIFO）与 H.264/HEVC 切片解析、DPB/POC/参考列表、旧式 `AVD_OP_EXEC` 指令流；H.264 960x544 21 帧（含 B 帧）与 HEVC 960x544 WPP 12 帧在真机全部完成 VP/PP DONE，显示顺序 Y 平面与 macOS VideoToolbox 逐像素一致（UV 有 ±10 舍入差）；`WidgetVideo` 已接入硬件后端（avcC/hvcC/长度前缀转 AnnexB、PTS 重排、NV12→BGRA，失败回落 FFmpeg 软件解码），桌面 `misa` 会话实测 HEVC 5s 片段呈现 108 帧、H.264 5s 片段呈现 106 帧（`/tmp/video_backend=avd`）；AVD 集成镜像 `5adfa1fdee8a39828d7abeb5c11bd1f9`；当前含 ACIO 修复的集成镜像 `351b8400c0f2a64629532a23af4ad28d`。`m4avtest avd` 固件/DART 探针保持通过 |
| USB-C / PD | **真机通过**：SN201202X 三端口（Back-middle/left/right）S0/APP/角色切换、SPMI 跨进程递归锁、完整 `DATA_STATUS`/DP SID/TBT/USB4/POWER/PD/合约 voltage-current/版本/partner identity 解析；`bsp_usbc_poll` 500 ms attach 去抖、host/source 角色与 `USBw 0x00`；Back-right Type-C DP `hpd=1`、4 lanes HBR3 (8100 Mb/s)、5120x2160；`/tmp/displayd.path`、`/tmp/usb_state` 诊断可用；PD probe 带 core register 完整性/mode/version/power 校验（仅接受 APP/APP1/PTCH/BOOT，修复 RX_IDENTITY 25B 读入 17B 栈缓冲的溢出），SPMI 锁为 PID+UUID owner 且失活/超时回收、RX/init 排空有超时，exec_cmd 检查 DATA1 任务结果码，PR swap 超时继续 1.4s STATUS 轮询，boot 角色顺序 host→source→USBw 且失败重试间隔 200ms，500 ms attach 去抖，overcurrent 日志边沿触发，拔出态不再重建 xHCI；DP 占用 ATC3 的 USB2-only xHCI 已启动（4 控制器），displayd 已实现/验证 500ms PD HPD 轮询与运行期 mode/surface 重编程（验证 `mode set 5120x2160` + `surface set ret=0`）。2026-12-26 修复 T8132 ACIO 启动序列（RTKit 后置 LSTX、严格 M3_STAT、根交换机 ROUTER_CS1..4 枚举）并经 `/bin/m4avtest acioforce <port> <usb4>` 真机验证 Back-middle/Back-left：RTKit v12、NHI hop_count=12、24 DART streams、ring0、`05ac:200e` 根交换机 7 端口枚举、unlock/cable-info/topology 与干净 stop 全部通过（镜像 MD5 `351b8400c0f2a64629532a23af4ad28d`）；实际 USB2 外设/物理热插拔/VBUS 验证与真实 USB4/TB 设备、软件连接管理器/tunnel 仍待现场验证 |
| GPU / 2D+3D | `libagx` 提供 Apple9 计算队列（SGX/ASC RTKit 启动、UAT VM、固件 256 项事件环排空）与 16 个 2D/几何预编译 compute kernel，另有 19 个离线预编译全屏 compute 内核（bricks/colorglass/grass/macgl/ocean/pixar/rainwin/shadertoy×11/tuner）；`bsp_g2d` 经 g2dd 跑通 fill/blit/blend/scale 与 ARGB→w30r 扫描转换；`m4pglc` + `bsp_g3d` 支持 portablegl 几何管线（color/lit/tex/texcol，稳定角色 VA、clear2+融合 color/texcol 单 launch、自适应细分、缓存 staging 与 uniform DMA）与全屏 compute 管线（SSBO raw 纹理采样、UBO、cubemap 6-face、render-scale）；14 个 3dapps/opengl 应用全部默认 GPU，如 ocean 207–237（noHUD 260–294）/rainwin 156–191/grass 47/pixar 141–144/colorglass 149–166/macgl 357–404/tuner 123–145 FPS@1280x720、bricks 886–902@608x400、cube 434–490@640x480（隔离无采样，应用侧背面剔除+4 帧批处理）、teapot 321–335 FPS，shadertoy effect 0 ~1666–1865 FPS@640x480（停桌面 cube 后隔离测量；sphere 93–108、balls ~227 via PGL_PROFILE）；demos 中 shadertoy/balls/grass/sphere 默认 GPU，cubemap 与 sphere 的 'l' Phong 模式仍为 CPU 解释器（见 docs/shared-code-changes.md §9.3、§12）；2026-12-27 修复 AGX 2D 不透明 fill/clean：`AGX_SHADER_FILL` 在真机返回成功但不写像素，opaque fill 改走 `AGX_SHADER_FILL_ALPHA`、clean 改走 16×16 DMA 纯色源 + `AGX_SHADER_SCALE`（保留任意 alpha，含 `graph_clear` 透明清屏）；`m4avtest g2dfill`（含新增 `graphclean alpha0`）与 `g2dscale`/`g2dsa`/`g2drot`/`g2dtri`/`g2dblur` 真机全部 `bad=0`，setup 黑底/切页重影修复；最新桌面镜像同时包含 `m4bootarm`、xfinder 合成器卡死修复（`MisaWM` `frame_blur=0` 快路径 + `desktopEpoch` 缓存失效；`xserverd` DRAW_FRAME 预算 80ms）、`ocean`/`teapot` 内置 `/apps/opengl` 打包（含图标）；干净构建镜像 `INITRAMFS.IMG` md5 `f2ce4406afdede52741fa8f190b97a00`（部署时注入 WiFi 配置后 md5 随之变化）；调试探针已清理 |

WiFi profile 实时日志（EwokOS 运行窗口内无需切 Linux）：
```sh
make -C hardwares/apple/m4/efi bundle PROFILE=wifi
cp hardwares/apple/m4/efi/INITRAMFS.IMG /tmp/INITRAMFS_WIFI.IMG
e2cp -p -O 0 -G 0 /path/to/network.json /tmp/INITRAMFS_WIFI.IMG:/etc/wlan/
# 部署 KERNEL.BIN + /tmp/INITRAMFS_WIFI.IMG 并写入 request 后一键重启
curl --connect-timeout 1 --max-time 2 http://<M4-IP>:8080/
```
凭据仅在部署时注入 ramfs 的 `/etc/wlan/network.json`，仓库内保持空配置；
77s WD1 守卫超时后自动复位回 Linux。

真机日志读取（回到 Linux 后）：
```sh
dd if=/dev/nvme0n1p4 bs=4096 skip=130286 count=1 2>/dev/null | od -An -tx4 -N32
dd if=/dev/nvme0n1p4 bs=4096 skip=130287 count=255 2>/dev/null | strings
```
